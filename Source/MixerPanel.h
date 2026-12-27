#pragma once

#include "MixerTheme.h"
#include "MixerWidgets.h"
#include "MixerInspector.h"
#include "Session.h"
#include "MR18Osc.h"
#include "Player.h"

// ============================================================================
// Aba MIXER: top bar (abas, transporte, globais, cenas de plugins) + strips
// (16 mono, AUX estéreo e MASTER fixo).
//
// Thread-safety:
//  - a UI roda na thread de mensagens; medidores leem SOMENTE atomics do
//    Player (rtaLevelDb/rtaPeak/master*) e o transporte lê getPositionSeconds()
//    (cache atômico), num timer de 30 Hz;
//  - nenhum I/O de disco, instanciação de plugin ou exportação é feito aqui:
//    slots e exportações só disparam os callbacks do MainComponent;
//  - S/M/ARM/faders/sends alteram a Session na thread de mensagens; mute/solo
//    chegam à thread de áudio pelo snapshot AudibilitySnapshot existente.
// ============================================================================
class MixerPanel : public juce::Component,
                   private juce::ChangeListener,
                   private juce::Timer
{
public:
    MixerPanel (Session& s, MR18Osc& o, Player& p)
        : session (s), osc (o), player (p), inspector (s, o, p)
    {
        topBar.onTabSelected = [this] (int t) { if (onTabSelected) onTabSelected (t); };
        topBar.onPlay = [this] { if (onPlay) onPlay(); };
        topBar.onStop = [this] { if (onStop) onStop(); };

        topBar.onClearSolo = [this]
        {
            for (int ch = 0; ch < kNumChannels; ++ch)
            {
                if (! session[ch].solo)
                    continue;

                session[ch].solo = false;
                osc.sendSolo (ch, false);
            }

            session.sendChangeMessage();
        };

        topBar.onMuteAll = [this]
        {
            for (int ch = 0; ch < kNumChannels; ++ch)
            {
                if (session[ch].muted)
                    continue;

                session[ch].muted = true;
                osc.sendMute (ch, true);
            }

            session.sendChangeMessage();
        };

        topBar.onMonoChanged = [this] (bool on) { player.setMasterMono (on); };

        topBar.onSceneClicked = [this] (int i) { if (onSceneClicked) onSceneClicked (i); };
        topBar.onSceneMenu = [this] (int i) { if (onSceneMenu) onSceneMenu (i); };

        addAndMakeVisible (topBar);

        // ---------------- Fader Flip / Sends-on-Faders ----------------
        // Apelidos da mesa (Bus 1..6 / FX 1..4) via MR18Osc (targets 1..10).
        flipBar.aliasFor = [this] (int target) { return osc.getMonitorBusName (target); };
        flipBar.onTargetSelected = [this] (int t) { setFaderFlipMode (t); };
        addAndMakeVisible (flipBar);

        // ---------------- viewport + strips ----------------
        // O holder é dono do viewport (deleteWhenRemoved): a ordem de destruição
        // fica: strips -> holder -> viewport.
        viewport.setViewedComponent (stripsHolder = new juce::Component(), true);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (8);
        viewport.getHorizontalScrollBar().setColour (juce::ScrollBar::thumbColourId, MixerTheme::border);
        viewport.getHorizontalScrollBar().setColour (juce::ScrollBar::trackColourId, MixerTheme::panel);
        viewport.getHorizontalScrollBar().setAutoHide (false);
        addAndMakeVisible (viewport);

        for (int i = 0; i < 17; ++i)
        {
            const bool isAux = (i == 16);
            auto* st = channelStrips.add (new MixerStripView (isAux ? MixerStripView::Kind::Aux
                                                                   : MixerStripView::Kind::Mono,
                                                             session, osc, player));
            st->setChannelIndex (i);
            st->setHeaderInfo (isAux ? "AUX" : juce::String (i + 1).paddedLeft ('0', 2),
                               isAux ? "STEREO" : "MONO");
            wireChannelStrip (*st);
            stripsHolder->addAndMakeVisible (st);
        }

        masterStrip = std::make_unique<MixerStripView> (MixerStripView::Kind::Master, session, osc, player);
        masterStrip->setHeaderInfo ("MASTER", "OUT L-R");
        masterStrip->onSelect = [this] { inspector.setTargetMaster(); };
        addAndMakeVisible (*masterStrip);

        addAndMakeVisible (inspector);

        session.addChangeListener (this);
        changeListenerCallback (nullptr);
        startTimerHz (30);
    }

    ~MixerPanel() override
    {
        stopTimer();
        session.removeChangeListener (this);
        player.setMasterMeterEnabled (false);
    }

    // ---------------- API usada pelo MainComponent ----------------
    std::function<void (const juce::String&)> onIpChosen;
    std::function<void (int ch, int slot)> onPluginSlotClicked;
    std::function<void (int ch, int slot)> onPluginRightClicked;

    std::function<void (int tab)> onTabSelected;
    std::function<void()> onPlay, onStop;
    std::function<void (int ch, bool armed)> onArmChanged;
    std::function<void (int)> onSceneClicked, onSceneMenu;   // cenas de plugins (topo do Mixer)
    std::function<double()> getBpm;

    void setScene (int i, const juce::String& label, const juce::String& tooltip, bool filled)
    {
        topBar.setScene (i, label, tooltip, filled);
    }

    void flashScene (int i) { topBar.flashScene (i); }

    void setIp (const juce::String& ip) { pendingIp = ip; }

    void conectar()
    {
        const auto ip = pendingIp.trim();

        if (ip.isEmpty())
            return;

        if (onIpChosen)
            onIpChosen (ip);

        (void) osc.connect (ip);
    }

    void setActiveTab (int t)
    {
        activeTab = t;
        topBar.setActiveTab (t);
    }

    // Fader Flip: troca o que os faders dos canais + fader mestre mostram e
    // controlam. 0 = Main LR (normal); 1..6 = Bus 1..6; 7..10 = FX 1..4.
    // Ao trocar, pede readback na fila dedicada do MR18Osc (message thread —
    // nunca na audio thread).
    void setFaderFlipMode (int t)
    {
        if (! FaderFlip::isValidTarget (t))
            return;

        const auto alias = t == FaderFlip::kMainLr ? juce::String()
                                                    : osc.getMonitorBusName (t);

        for (auto* st : channelStrips)
            st->setFaderFlipTarget (t);

        masterStrip->setFaderFlipTarget (t, alias);
        flipBar.setTarget (t);

        // Readback na fila dedicada do MR18Osc só para alvo com escrita OSC
        // confirmada; alvo sem suporte ficaria em local/referência.
        if (t != FaderFlip::kMainLr && FaderFlip::hasConfirmedOscWrite (t))
            osc.requestFaderFlipReadback (t);

        for (auto* st : channelStrips)
            st->refresh();

        masterStrip->refresh();
    }

    void paint (juce::Graphics& g) override { g.fillAll (MixerTheme::bg); }

    void resized() override
    {
        auto r = getLocalBounds();
        topBar.setBounds (r.removeFromTop (MixerTheme::topBarHeight));
        flipBar.setBounds (r.removeFromTop (MixerTheme::faderFlipBarHeight));
        inspector.setBounds (r.removeFromBottom (MixerTheme::inspectorHeight));

        r.reduce (12, 10);

        masterStrip->setBounds (r.removeFromRight (MixerTheme::masterStripWidth).withTrimmedBottom (8));
        r.removeFromRight (MixerTheme::masterSeparator);

        viewport.setBounds (r);

        const int holderH = juce::jmax (0, r.getHeight() - 8);   // barra de rolagem 8 px
        stripsHolder->setSize (MixerTheme::mixerContentWidth, holderH);

        int x = 0;
        for (int i = 0; i < 16; ++i)
        {
            channelStrips[i]->setBounds (x, 0, MixerTheme::monoStripWidth, holderH);
            x += MixerTheme::monoStripWidth + MixerTheme::stripGap;
        }

        channelStrips[16]->setBounds (x, 0, MixerTheme::auxStripWidth, holderH);
    }private:
    // ---------------- ligação dos strips ----------------
    void wireChannelStrip (MixerStripView& st)
    {
        const int ch = st.getChannelIndex();

        st.onSelect = [this, ch]
        {
            if (ch < 0)
                return;

            inspector.setTargetChannel (ch);
            session.selected = ch;
            session.sendChangeMessage();
        };

        st.onNameChanged = [this, ch] (const juce::String& text)
        {
            if (ch < 0)
                return;

            session[ch].name = text;
            osc.sendName (ch, text);
            session.sendChangeMessage();
        };

        st.onSoloChanged = [this, ch] (bool on)
        {
            if (ch < 0)
                return;

            session[ch].solo = on;
            osc.sendSolo (ch, on);
            session.sendChangeMessage();
        };

        st.onMuteChanged = [this, ch] (bool on)
        {
            if (ch < 0)
                return;

            session[ch].muted = on;
            osc.sendMute (ch, on);
            session.sendChangeMessage();
        };

        st.onArmChanged = [this, ch] (bool on)
        {
            if (onArmChanged)
                onArmChanged (ch, on);
        };

        st.onSlotClicked = [this, ch] (int slot)
        {
            if (onPluginSlotClicked) onPluginSlotClicked (ch, slot);
        };

        st.onSlotRightClicked = [this, ch] (int slot)
        {
            if (onPluginRightClicked) onPluginRightClicked (ch, slot);
        };
    }

    void changeListenerCallback (ChangeBroadcaster*) override
    {
        // Oculto (aba Timeline/Gravação ativa): não repinta os strips/master/
        // inspector agora. Durante o play com OSC ligado, o Session dispara a
        // cada update (faders, varredura de solo/send levels) e isto saturava a
        // thread de mensagens — travando a área das tracks, que fica atrás do
        // mixer oculto. Marca pendência; ao abrir a aba Mixer (ou no primeiro
        // timer já visível) refreshAll() atualiza tudo de uma vez.
        if (! isShowing())
        {
            mixerRefreshPending = true;
            return;
        }

        refreshAll();
    }

    void refreshAll()
    {
        mixerRefreshPending = false;

        for (auto* st : channelStrips)
        {
            st->setSelected (session.selected == st->getChannelIndex()
                             || (st->getChannelIndex() == 16 && (session.selected == 16 || session.selected == 17)));
            st->refresh();
        }

        masterStrip->refresh();
        topBar.setMonoState (player.isMasterMono());
        topBar.setConnectionStatus (session.oscConnected, mixerName());

        // Apelidos de Bus/FX chegam via OSC (/bus/N/config/name, /fxsend/N/config/name).
        flipBar.refreshLabels();

        // O mestre em Fader Flip acompanha o apelido atualizado do alvo ativo.
        const int flipTarget = flipBar.getTarget();
        masterStrip->setFaderFlipTarget (flipTarget,
                                         flipTarget == FaderFlip::kMainLr
                                             ? juce::String()
                                             : osc.getMonitorBusName (flipTarget));

        // O Inspector segue o canal selecionado em qualquer lugar do app.
        if (session.selected != lastInspectorSelected)
        {
            lastInspectorSelected = session.selected;
            inspector.setTargetChannel (session.selected);   // já faz refresh
        }
        else
        {
            inspector.refresh();
        }
    }

    // Ao voltar a ficar visível (usuário abriu a aba Mixer), repinta tudo de
    // uma vez — compensa o skip do changeListenerCallback enquanto oculto.
    void visibilityChanged() override
    {
        if (isShowing())
            refreshAll();
    }

    void timerCallback() override
    {
        const bool showing = isShowing();
        player.setMasterMeterEnabled (showing);

        if (! showing)
            return;

        // Cobre também o caso em que o mixer já nasce visível/sendo exibido sem
        // visibilityChanged() (ex.: janela aparece com a aba Mixer ativa).
        if (mixerRefreshPending)
            refreshAll();

        // Badges de latência dos plugins (~3 Hz): o slot pode ficar pronto
        // depois do refresh do Session; ler getLatencySamples é barato.
        if (++uiTick % 10 == 0)
            for (auto* st : channelStrips)
                st->refreshSlotLatencies();

        const double pos = player.getPositionSeconds();
        const double bpm = getBpm ? getBpm() : 120.0;
        topBar.setClock (pos, bpm);
        topBar.setPlaying (player.isPlaying());
        topBar.setConnectionStatus (session.oscConnected, mixerName());

        auto peakDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -90.0f); };

        // VU = maior entre o que ENTRA da mesa pela USB e o que o app ENVIA
        // pela USB (Click/guia/VS saem pela USB: antes só apareciam no M Air).
        auto levelDb = [this] (int ch)
        {
            return juce::jmax (player.getInputLevelDb (ch), player.getOutputLevelDb (ch));
        };

        for (int i = 0; i < 16; ++i)
            channelStrips[i]->setMeterValues (levelDb (i),
                                              juce::jmax (peakDb (player.getInputPeak (i)), player.getOutputLevelDb (i)),
                                              -90.0f, -90.0f);

        // AUX estéreo: L = canal 17, R = canal 18 (índices 16 e 17).
        channelStrips[16]->setMeterValues (levelDb (16),
                                           juce::jmax (peakDb (player.getInputPeak (16)), player.getOutputLevelDb (16)),
                                           levelDb (17),
                                           juce::jmax (peakDb (player.getInputPeak (17)), player.getOutputLevelDb (17)));

        masterStrip->setMeterValues (player.getMasterLevelDb (0), player.getMasterPeakDb (0),
                                     player.getMasterLevelDb (1), player.getMasterPeakDb (1));
        masterStrip->setLufsValue (player.getMasterLufs());
    }

    juce::String mixerName() const
    {
        return session.mixerUsbRecognized ? juce::String ("MR18 USB") : juce::String ("MR18");
    }

private:
    Session& session;
    MR18Osc& osc;
    Player& player;

    int activeTab = 0;
    int uiTick = 0;
    int lastInspectorSelected = -1;
    bool mixerRefreshPending = true;   // atualização adiada enquanto a aba Mixer está oculta
    juce::String pendingIp;

    MixerTopBar topBar;
    FaderFlipBar flipBar;
    juce::Viewport viewport;
    juce::Component* stripsHolder = nullptr;   // dono: viewport (deleteWhenRemoved)
    juce::OwnedArray<MixerStripView> channelStrips;   // 16 mono + AUX (índice 16)
    std::unique_ptr<MixerStripView> masterStrip;
    ChannelInspectorView inspector;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerPanel)
};
