#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

#include "MR18Osc.h"
#include "Session.h"
#include "BinaryData.h"

// Mixer visual "M AIR Edit" (HTML embutido) controlando a mesa MR18 via OSC.
//
// A página é um recurso embutido (Source/interface.html -> BinaryData). Ela roda
// dentro de um WebBrowserComponent e conversa com o C++ por navegação para um
// endereço reservado (http://mr18-bridge.local/<ação>?...): o app intercepta a
// navegação em pageAboutToLoad, envia o comando OSC e cancela a navegação
// (return false). Nada sai para a rede nesse endereço.
class MixerWebPanel : public juce::Component, public juce::ChangeListener, private juce::Timer
{
public:
    MixerWebPanel (Session& s, MR18Osc& o)
        : session (s), osc (o)
    {
        session.addChangeListener (this);
        browser.onPageAboutToLoad = [this] (const juce::String& url) { return handlePageAboutToLoad (url); };
        addAndMakeVisible (browser);
        startTimerHz (20);
    }

    ~MixerWebPanel() override
    {
        session.removeChangeListener (this);
        stopTimer();
    }

    // Níveis (pico linear 0..1) por strip, vindos do áudio de entrada real.
    void setMeterLevels (const std::vector<float>& levels)
    {
        latestLevels = levels;
    }

    void changeListenerCallback (juce::ChangeBroadcaster* source) override
    {
        if (source == &session)
            syncPending = true;   // o timer empurra o estado via mr18Sync() (sem reload)
    }

    void resized() override
    {
        browser.setBounds (getLocalBounds());
        if (! loadedOnce)
        {
            loadedOnce = true;
            reload();
        }
    }

    void visibilityChanged() override
    {
        if (isVisible())
            reload();   // reabre sempre que a aba Mixer volta a aparecer (nomes/inserts frescos)
    }

    // Recarrega a página embutida (nomes de canais e inserts atualizados).
    void reload()
    {
        if (! isVisible())
            return;

        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("MR18Daw");
        dir.createDirectory();

        auto file = dir.getChildFile ("mixer.html");
        file.replaceWithText (buildHtml());

        browser.goToURL ("file://" + file.getFullPathName());
    }

    // Insert clicado no mixer (canal 0-based, slot 0..4).
    std::function<void (int, int)> onPluginSlotClicked;

    // Executa um comando JS na página embutida (usado p/ rótulos In/Out).
    void runJavascript (const juce::String& js)
    {
        if (isVisible())
            browser.goToURL ("javascript:" + js);
    }

private:
    //------------------------------------------------------------------
    // WebBrowserComponent com o gancho de navegação exposto por callback.
    class BridgeBrowser : public juce::WebBrowserComponent
    {
    public:
        BridgeBrowser()
            : juce::WebBrowserComponent (juce::WebBrowserComponent::Options{}
                                             .withKeepPageLoadedWhenBrowserIsHidden())
        {
        }

        std::function<bool (const juce::String&)> onPageAboutToLoad;

        bool pageAboutToLoad (const juce::String& url) override
        {
            return onPageAboutToLoad ? onPageAboutToLoad (url) : true;
        }
    };

    //------------------------------------------------------------------
    juce::String buildHtml() const
    {
        juce::String html = juce::String::fromUTF8 (BinaryData::interface_html,
                                                   BinaryData::interface_htmlSize);

        // Nomes reais dos canais (na ordem dos strips do HTML):
        // 0..14 = canais 1..15; 15 = Aux 1 (canal 17).
        juce::Array<juce::var> names;
        for (int i = 0; i < 15; ++i)
            names.add (session[i].name);
        names.add (session[16].name);

        html = html.replace ("var MR18_CH_NAMES=[]; // __MR18_NAMES__",
                             "var MR18_CH_NAMES=" + juce::JSON::toString (juce::var (names)) + ";");

        // Inserts (plugins VST/AU da cadeia de cada canal): nomes reais por slot.
        juce::Array<juce::var> inserts;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            const auto& chain = session[ch].chain;

            juce::Array<juce::var> slotNames;
            const int chainSize = static_cast<int> (chain.size());
            #pragma clang diagnostic push
            #pragma clang diagnostic ignored "-Wshorten-64-to-32"
            for (int k = 0; k < 5; ++k)
                slotNames.add (k < chainSize ? chain[(size_t) k].name : juce::String());
            #pragma clang diagnostic pop
            inserts.add (juce::var (slotNames));
        }

        html = html.replace ("var MR18_INSERTS=[]; // __MR18_INSERTS__",
                             "var MR18_INSERTS=" + juce::JSON::toString (juce::var (inserts)) + ";");

        // Ganho atual de cada canal (dB) para o controle de ganho do strip.
        juce::Array<juce::var> gains;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            gains.add (session[ch].p[(size_t) pGain]);
        }

        html = html.replace ("var MR18_GAINS=[]; // __MR18_GAINS__",
                             "var MR18_GAINS=" + juce::JSON::toString (juce::var (gains)) + ";");

        // Estado do solo (S) por strip + conexão OSC (indicador na página).
        juce::Array<juce::var> solos;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            solos.add (session[ch].solo);
        }

        html = html.replace ("var MR18_SOLOS=[]; // __MR18_SOLOS__",
                             "var MR18_SOLOS=" + juce::JSON::toString (juce::var (solos)) + ";");

        // Compressor (dyn/on) por strip: o botao Comp do mixer liga/desliga o comp da mesa.
        juce::Array<juce::var> comps;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            comps.add (session[ch].p[(size_t) pDynOn] != 0.0);
        }

        html = html.replace ("var MR18_COMPS=[]; // __MR18_COMPS__",
                             "var MR18_COMPS=" + juce::JSON::toString (juce::var (comps)) + ";");

        // Faders (dB) e mutes atuais vindos da mesa.
        juce::Array<juce::var> faders, mutes;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            faders.add (normToDb (session[ch].fader));
            mutes.add (session[ch].muted);
        }

        html = html.replace ("var MR18_FADERS=[]; // __MR18_FADERS__",
                             "var MR18_FADERS=" + juce::JSON::toString (juce::var (faders)) + ";");
        html = html.replace ("var MR18_MUTES=[]; // __MR18_MUTES__",
                             "var MR18_MUTES=" + juce::JSON::toString (juce::var (mutes)) + ";");
        html = html.replace ("var MR18_MASTER_DB=-17.8; // __MR18_MASTER_DB__",
                             "var MR18_MASTER_DB=" + juce::String (normToDb (osc.getMainFader()), 1) + ";");

        html = html.replace ("var MR18_OSC=false; // __MR18_OSC__",
                             juce::String ("var MR18_OSC=") + (session.oscConnected ? "true" : "false") + ";");
        return html;
    }

    bool handlePageAboutToLoad (const juce::String& url)
    {
        const juce::String prefix ("http://mr18-bridge.local/");
        if (! url.startsWithIgnoreCase (prefix))
            return true;   // navegação normal (a própria página local)

        const auto rest = url.substring (prefix.length());
        const auto action = rest.upToFirstOccurrenceOf ("?", false, false);
        const auto query = rest.fromFirstOccurrenceOf ("?", false, false);

        juce::StringPairArray params;
        for (auto& token : juce::StringArray::fromTokens (query, "&", ""))
        {
            const auto key = token.upToFirstOccurrenceOf ("=", false, false);
            const auto value = token.fromFirstOccurrenceOf ("=", false, false);
            if (key.isNotEmpty())
                params.set (key, value);
        }

        const int strip = params.getValue ("strip", "-1").getIntValue();
        const int ch = params.getValue ("ch", "-1").getIntValue();
        const double db = params.getValue ("db", "-999").getDoubleValue();

        if (action == "fader")
        {
            const float norm = dbToNorm (db);

            if (ch >= 0 && ch < kNumChannels)
            {
                osc.sendFader (ch, norm);                           // canal da mesa (0-based)
                session[ch].fader = norm;
                session.sendChangeMessage();
            }
            else if (strip == 17)
                osc.sendMonitorBusVolume (7, norm);                 // legado: FX 1 = FXSnd 1
            else if (strip == 18)
                osc.sendMonitorBusVolume (8, norm);                 // legado: FX 2 = FXSnd 2
        }
        else if (action == "mute")
        {
            const bool on = params.getValue ("on", "0").getIntValue() != 0;
            if (ch >= 0 && ch < kNumChannels)
            {
                osc.sendMute (ch, on);
                session[ch].muted = on;
                session.sendChangeMessage();
            }
        }
        else if (action == "lr")
        {
            const float norm = dbToNorm (db);
            osc.sendMainFader (norm);
            osc.setMainFader (norm);
            syncPending = true;
        }
        else if (action == "bus")
        {
            // Aba Main: faders dos buses 1..6.
            const int bus = params.getValue ("bus", "-1").getIntValue();
            if (bus >= 0 && bus < 6)
                osc.sendMonitorBusVolume (bus + 1, dbToNorm (db));
        }
        else if (action == "send")
        {
            // Aba Sends: envio do canal para Bus 1..6 / FXSnd 1..2 (valor 0..100).
            const int sendCh = params.getValue ("ch", "-1").getIntValue();
            const int target = params.getValue ("target", "-1").getIntValue();
            const double value = params.getValue ("value", "0").getDoubleValue();
            if (sendCh >= 0 && sendCh < 16 && target >= 0 && target < MR18Osc::kMonitorTargets)
                osc.sendChannelMonitorSend (sendCh, target + 1, (float) juce::jlimit (0.0, 1.0, value / 100.0));
        }
        else if (action == "mgroup")
        {
            const int group = params.getValue ("group", "-1").getIntValue();
            const bool on = params.getValue ("on", "0").getIntValue() != 0;
            if (group >= 0 && group < 4)
                osc.sendMuteGroup (group, on);
        }
        else if (action == "plugin")
        {
            // Insert do mixer: abre o editor (slot ocupado) ou a lista (slot vazio).
            const int slot = params.getValue ("slot", "-1").getIntValue();
            if (onPluginSlotClicked)
                onPluginSlotClicked (ch, slot);
        }
        else if (action == "name")
        {
            // Nome editável no strip: envia para a mesa e atualiza o app.
            const auto name = juce::URL::removeEscapeChars (params.getValue ("name", ""));
            if (ch >= 0 && ch < kNumChannels && name.isNotEmpty())
            {
                osc.sendName (ch, name);
                session[ch].name = name;
                session.sendChangeMessage();
            }
        }
        else if (action == "gain")
        {
            // Ganho do pré-amplificador (valor em dB) -> mesa.
            const double gainDb = params.getValue ("db", "0").getDoubleValue();
            if (ch >= 0 && ch < 16)
            {
                osc.sendParam (ch, pGain, gainDb);
                session[ch].p[pGain] = juce::jlimit (-12.0, 60.0, gainDb);
                session.sendChangeMessage();
            }
        }
        else if (action == "solo")
        {
            // Solo: envia para a mesa REAL (comando /ch/NN/solo) E atualiza o estado local.
            const bool on = params.getValue ("on", "0").getIntValue() != 0;
            if (ch >= 0 && ch < kNumChannels)
            {
                osc.sendSolo (ch, on);
                session[ch].solo = on;
                session.sendChangeMessage();
            }
        }
        else if (action == "comp")
        {
            // Compressor do canal (dyn/on): o solo da MR18 e somente leitura via OSC
            // (/-stat/solosw/NN nao aceita escrita), entao o botao Comp assume o lugar do S.
            const bool on = params.getValue ("on", "0").getIntValue() != 0;
            if (ch >= 0 && ch < kNumChannels)
            {
                osc.sendParam (ch, pDynOn, on ? 1.0 : 0.0);
                session[ch].p[(size_t) pDynOn] = on ? 1.0 : 0.0;
                session.sendChangeMessage();
            }
        }
        else if (action == "in")
        {
            showIoMenu (strip, true);
        }
        else if (action == "out")
        {
            showIoMenu (strip, false);
        }

        return false;   // cancela a navegação: era só um comando
    }

    // Menu nativo de In/Out de um strip (atualiza o rótulo na página).
    void showIoMenu (int strip, bool input)
    {
        juce::StringArray items;

        if (input)
        {
            items.add ("OFF");
            items.add (juce::String::fromUTF8 ("METRÔNOMO"));
            for (int c = 1; c <= 16; ++c) items.add ("IN " + juce::String (c));
            items.add ("IN 17/18");
        }
        else
        {
            items.add ("OFF");
            items.add ("Master (L/R)");
            for (int c = 1; c <= kNumChannels; ++c) items.add ("OUT " + juce::String (c));
        }

        juce::PopupMenu menu;
        for (int i = 0; i < items.size(); ++i)
            menu.addItem (i + 1, items[i]);

        juce::Component::SafePointer<MixerWebPanel> safe (this);
        juce::PopupMenu::dismissAllActiveMenus();
        menu.showMenuAsync (juce::PopupMenu::Options(),
            [safe, strip, input, items] (int result)
            {
                if (safe == nullptr || result <= 0) return;
                const auto text = items[result - 1].replace ("'", "\\'");
                safe->runJavascript ("mr18SetIo(" + juce::String (strip) + ",'"
                                     + (input ? "in" : "out") + "','" + text + "')");
            });
    }

    // Valor normalizado da X Air (0..1; 0.75 = 0 dB) -> dB exibido (inversa de dbToNorm).
    static double normToDb (double v)
    {
        if (v <= 0.0)
            return -999.0;

        // Limiares = norm em -10/-30/-60 dB pela curva de dbToNorm: 0.5 / 0.25 / 0.0625.
        if (v >= 0.5)    return (v - 0.75)   / 0.025;
        if (v >= 0.25)   return (v - 0.625)  / 0.0125;
        if (v >= 0.0625) return (v - 0.4375) / 0.00625;

        return (v - 0.1875) / 0.00208333333;
    }

    // Estado atual completo p/ mr18Sync() na pagina (console -> UI sem reload).
    juce::String buildSyncJs() const
    {
        juce::Array<juce::var> faders, mutes, solos, gains, comps;
        for (int i = 0; i < 16; ++i)
        {
            const int ch = (i == 15) ? 16 : i;
            faders.add (normToDb (session[ch].fader));
            mutes.add (session[ch].muted);
            solos.add (session[ch].solo);
            comps.add (session[ch].p[(size_t) pDynOn] != 0.0);
            gains.add (session[ch].p[(size_t) pGain]);
        }

        juce::String js = "mr18Sync({osc:";
        js << (session.oscConnected ? "true" : "false");
        js << ",faders:"  << juce::JSON::toString (juce::var (faders));
        js << ",mutes:"   << juce::JSON::toString (juce::var (mutes));
        js << ",solos:"   << juce::JSON::toString (juce::var (solos));
        js << ",comps:"   << juce::JSON::toString (juce::var (comps));
        js << ",gains:"   << juce::JSON::toString (juce::var (gains));
        js << ",masterDb:" << juce::String (normToDb (osc.getMainFader()), 1);
        js << ",masterMuted:" << (osc.isMainMuted() ? "true" : "false");
        js << "});";
        return js;
    }

    // dB (escala exibida) -> valor normalizado da X Air (0..1; 0.75 = 0 dB).
    // Inversa exata da curva usada na página remota (fmtXAirDb).
    static float dbToNorm (double db)
    {
        if (db <= -90.0)
            return 0.0f;

        db = juce::jlimit (-90.0, 10.0, db);

        double v;
        if (db < -60.0)      v = db * 0.00208333333 + 0.1875;
        else if (db < -30.0)  v = db * 0.00625 + 0.4375;
        else if (db < -10.0)  v = db * 0.0125 + 0.625;
        else                 v = db * 0.025 + 0.75;

        return (float) juce::jlimit (0.0, 1.0, v);
    }

    Session& session;
    MR18Osc& osc;
    BridgeBrowser browser;
    bool loadedOnce = false;
    std::vector<float> latestLevels;   // recebido da mesa
    std::vector<float> shownLevels;    // último enviado (decaimento entre pacotes)
    bool syncPending = true;
    int syncTicks = 0;

    void timerCallback() override
    {
        if (! isVisible())
            return;

        // Sincroniza UI <- mesa via JS (sem reload): na mudanca de estado
        // e periodicamente (indicador OSC, drag nao e interrompido).
        ++syncTicks;
        if (syncPending || syncTicks % 30 == 0)
        {
            browser.goToURL ("javascript:typeof mr18Sync==='function'&&(" + buildSyncJs() + ");");
            syncPending = false;
        }

        if (! latestLevels.empty())
        {
            shownLevels = latestLevels;
            latestLevels.clear();
        }

        if (shownLevels.empty())
            return;

        bool any = false;
        for (auto& v : shownLevels)
        {
            v *= 0.9f;
            if (v > 0.0005f) any = true;
            else             v = 0.0f;
        }

        juce::String js = "mr18Levels([";
        for (size_t i = 0; i < shownLevels.size(); ++i)
        {
            if (i > 0) js << ",";
            js << juce::String (shownLevels[i], 4);
        }
        js << "]);";

        browser.goToURL ("javascript:" + js);

        if (! any)
            shownLevels.clear();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerWebPanel)
};
