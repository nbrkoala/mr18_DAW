#pragma once

#include "LatencyTools.h"
#include "MixerTheme.h"
#include "Player.h"
#include "AppSettings.h"

// ============================================================================
// Teste de latência real por loopback (Fase 2 — item 5).
//
// Cabo físico de uma saída da MR18 para uma entrada. O app envia um sinal PRBS
// curto (~32 ms) na saída escolhida e captura a entrada escolhida, sem alocar
// nem bloquear na thread de áudio (ver Player::startLoopbackProbe). A correlação
// cruzada (LatencyTools::Loopback::findDelay) devolve o atraso de ida e volta;
// comparado com a estimativa do driver (getInputLatency + getOutputLatency),
// mostra o delta não declarado (conversor/USB/mesa) e salva a calibração por
// dispositivo em AppSettings.
// ============================================================================
class LoopbackDialogComponent : public juce::Component,
                                private juce::Timer
{
public:
    std::function<void()> onCalibrationChanged;   // Main salva settings.xml
    std::function<bool()> isBusy;                 // reprodução/gravação em andamento?

    LoopbackDialogComponent (Player& p, juce::AudioDeviceManager& dm, AppSettings& s)
        : player (p), deviceManager (dm), settings (s)
    {
        addAndMakeVisible (titleLabel);
        titleLabel.setText (juce::String::fromUTF8 ("Medir latência real (loopback)"), juce::dontSendNotification);
        titleLabel.setFont (juce::Font (15.0f, juce::Font::bold));
        titleLabel.setColour (juce::Label::textColourId, MixerTheme::textPrimary);

        addAndMakeVisible (infoLabel);
        infoLabel.setText (juce::String::fromUTF8 (
            "1. Pare a reprodução e a gravação.\n"
            "2. Saída/Entrada = canais do interface (USB da MR18), NÃO buses/LR da mesa.\n"
            "3. Marque \"Incluir plugins\" para medir ATRAVESSANDO a cadeia do canal escolhido.\n"
            "4. Cable a saída até a entrada; o medidor mostra se o retorno chega.\n"
            "5. Iniciar: envia um sinal curto e mostra só o TOTAL medido."),
            juce::dontSendNotification);
        infoLabel.setFont (juce::Font (12.0f));
        infoLabel.setJustificationType (juce::Justification::topLeft);
        infoLabel.setMinimumHorizontalScale (0.8f);
        infoLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        setupCombo (outBox);
        setupCombo (inBox);
        addAndMakeVisible (outBox);
        addAndMakeVisible (inBox);

        addAndMakeVisible (outLabel);
        outLabel.setText (juce::String::fromUTF8 ("Saída (envia o sinal)"), juce::dontSendNotification);
        addAndMakeVisible (inLabel);
        inLabel.setText (juce::String::fromUTF8 ("Entrada (captura o retorno)"), juce::dontSendNotification);

        for (auto* l : { &outLabel, &inLabel })
        {
            l->setFont (juce::Font (11.0f));
            l->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        }

        chainToggle.setButtonText (juce::String::fromUTF8 ("Incluir plugins (mede atravessando a cadeia do canal)"));
        chainToggle.setColour (juce::ToggleButton::textColourId, MixerTheme::textSecondary);
        chainToggle.setColour (juce::ToggleButton::tickColourId, MixerTheme::focus);
        chainToggle.onClick = [this] { onChainToggled(); };
        addAndMakeVisible (chainToggle);

        setupButton (startButton, MixerTheme::interactive, MixerTheme::textPrimary, true);
        startButton.setButtonText (juce::String::fromUTF8 ("Iniciar medição"));
        startButton.onClick = [this] { startMeasurement(); };

        setupButton (clearButton, MixerTheme::surface, MixerTheme::textSecondary, false);
        clearButton.setButtonText (juce::String::fromUTF8 ("Limpar calibração"));
        clearButton.onClick = [this]
        {
            settings.loopbackDeviceName.clear();
            settings.loopbackOffsetMs = 0.0;
            settings.loopbackMeasuredMs = 0.0;

            if (onCalibrationChanged)
                onCalibrationChanged();

            refreshCalibrationLabel();
            setStatus (juce::String::fromUTF8 ("Calibração removida."), MixerTheme::textSecondary);
        };

        setupButton (closeButton, MixerTheme::surface, MixerTheme::textSecondary, false);
        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            stopTimer();
            player.cancelLoopbackProbe();

            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        };

        addAndMakeVisible (startButton);
        addAndMakeVisible (clearButton);
        addAndMakeVisible (closeButton);

        addAndMakeVisible (signalLabel);
        signalLabel.setFont (MixerTheme::monoFont (11.0f, false));
        signalLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        signalLabel.setJustificationType (juce::Justification::centredLeft);
        signalLabel.setText (juce::String::fromUTF8 ("Medidor de retorno: ocioso."),
                             juce::dontSendNotification);

        addAndMakeVisible (resultLabel);
        resultLabel.setFont (MixerTheme::monoFont (11.5f, false));
        resultLabel.setJustificationType (juce::Justification::topLeft);
        resultLabel.setMinimumHorizontalScale (0.7f);
        resultLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        addAndMakeVisible (calLabel);
        calLabel.setFont (MixerTheme::monoFont (10.5f, false));
        calLabel.setJustificationType (juce::Justification::centredLeft);
        calLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);

        refreshDeviceChoices();
        refreshCalibrationLabel();
        setStatus (juce::String::fromUTF8 ("Pronto. Escolha a saída e a entrada e clique em Iniciar."),
                   MixerTheme::textSecondary);
    }

    ~LoopbackDialogComponent() override
    {
        stopTimer();
        player.cancelLoopbackProbe();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 14);

        titleLabel.setBounds (r.removeFromTop (24));
        r.removeFromTop (4);
        infoLabel.setBounds (r.removeFromTop (78));
        r.removeFromTop (8);

        auto row = r.removeFromTop (22);
        outLabel.setBounds (row.removeFromLeft (180));
        row.removeFromLeft (8);
        outBox.setBounds (row.removeFromLeft (juce::jmin (260, row.getWidth())));
        r.removeFromTop (4);

        row = r.removeFromTop (22);
        inLabel.setBounds (row.removeFromLeft (180));
        row.removeFromLeft (8);
        inBox.setBounds (row.removeFromLeft (juce::jmin (260, row.getWidth())));
        r.removeFromTop (4);

        chainToggle.setBounds (r.removeFromTop (22));
        r.removeFromTop (10);

        auto buttons = r.removeFromTop (30);
        startButton.setBounds (buttons.removeFromLeft (130));
        buttons.removeFromLeft (8);
        clearButton.setBounds (buttons.removeFromLeft (140));
        auto buttonsRight = buttons;
        closeButton.setBounds (buttonsRight.removeFromRight (84));
        r.removeFromTop (10);

        signalLabel.setBounds (r.removeFromTop (18));
        meterRect = r.removeFromTop (10).reduced (0, 3);   // barra do medidor
        r.removeFromTop (6);

        resultLabel.setBounds (r.removeFromTop (juce::jmax (64, r.getHeight() - 26)));
        calLabel.setBounds (r.removeFromBottom (22));
    }

    void paint (juce::Graphics& g) override
    {
        // Barra do medidor de retorno (preenchida pelo pico capturado na entrada).
        if (meterRect.getWidth() <= 0 || meterRect.getHeight() <= 0)
            return;

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (meterRect.toFloat(), 3.0f);
        g.setColour (MixerTheme::border);
        g.drawRoundedRectangle (meterRect.toFloat(), 3.0f, 1.0f);

        if (meterActive && meterLevel > 0.0f)
        {
            // 0..1 -> largura; cor: verde com sinal, âmbar fraco.
            const float w = juce::jlimit (0.0f, 1.0f, meterLevel) * (float) meterRect.getWidth();
            const bool strong = meterLevel >= 0.01f;   // ~ -40 dBFS
            g.setColour (strong ? MixerTheme::ledOn : MixerTheme::amber);
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) meterRect.getX(),
                                                            (float) meterRect.getY(),
                                                            w, (float) meterRect.getHeight()), 3.0f);
        }
    }

private:
    void setupCombo (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
        box.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, MixerTheme::border);
        box.setColour (juce::ComboBox::focusedOutlineColourId, MixerTheme::focus);
        box.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
    }

    void setupButton (juce::TextButton& b, juce::Colour bg, juce::Colour fg, bool strong)
    {
        b.setColour (juce::TextButton::buttonColourId, bg);
        b.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        b.setColour (juce::TextButton::textColourOffId, fg);
        b.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        (void) strong;
    }

    void refreshDeviceChoices()
    {
        outBox.clear (juce::dontSendNotification);
        inBox.clear (juce::dontSendNotification);

        if (auto* dev = deviceManager.getCurrentAudioDevice())
        {
            const auto outs = dev->getOutputChannelNames();
            const auto ins  = dev->getInputChannelNames();

            for (int i = 0; i < outs.size(); ++i)
                outBox.addItem (juce::String (i + 1) + " - " + outs[i], i + 1);

            for (int i = 0; i < ins.size(); ++i)
                inBox.addItem (juce::String (i + 1) + " - " + ins[i], i + 1);

            // Restaura a última seleção (entrada/saída); senão cai no último canal.
            if (! outs.isEmpty())
            {
                const bool hasSaved = settings.loopbackOutCh >= 1 && settings.loopbackOutCh <= outs.size();
                outBox.setSelectedId (hasSaved ? settings.loopbackOutCh : outs.size(), juce::dontSendNotification);
            }

            if (! ins.isEmpty())
            {
                const bool hasSaved = settings.loopbackInCh >= 1 && settings.loopbackInCh <= ins.size();
                inBox.setSelectedId (hasSaved ? settings.loopbackInCh : ins.size(), juce::dontSendNotification);
            }
        }

        const bool ok = outBox.getNumItems() > 0 && inBox.getNumItems() > 0;
        startButton.setEnabled (ok);

        if (! ok)
            setStatus (juce::String::fromUTF8 ("Nenhum dispositivo de áudio aberto."), MixerTheme::amber);
    }

    void refreshCalibrationLabel()
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        const auto devName = dev != nullptr ? dev->getName() : juce::String();

        if (devName.isNotEmpty() && settings.loopbackDeviceName == devName && settings.loopbackMeasuredMs > 0.0)
        {
            const double off = settings.loopbackOffsetMs;
            calLabel.setText (juce::String::fromUTF8 ("Calibração ativa (") + devName + "): "
                                  + (off >= 0.0 ? "+" : "-") + LatencyTools::formatMs (std::abs (off)) + " ms"
                                  + juce::String::fromUTF8 (" | medido no loopback: ")
                                  + LatencyTools::formatMs (settings.loopbackMeasuredMs) + " ms",
                              juce::dontSendNotification);
        }
        else
        {
            calLabel.setText (juce::String::fromUTF8 ("Sem calibração de loopback para este dispositivo."),
                              juce::dontSendNotification);
        }
    }

    void setStatus (const juce::String& text, juce::Colour colour)
    {
        resultLabel.setColour (juce::Label::textColourId, colour);
        resultLabel.setText (text, juce::dontSendNotification);
    }

    void setControlsEnabled (bool enabled)
    {
        startButton.setEnabled (enabled && outBox.getNumItems() > 0 && inBox.getNumItems() > 0);
        outBox.setEnabled (enabled);
        inBox.setEnabled (enabled);
        chainToggle.setEnabled (enabled);
        clearButton.setEnabled (enabled);
    }

    // Canais (0-based) que têm ao menos um plugin carregado na cadeia.
    std::vector<int> channelsWithPlugins() const
    {
        std::vector<int> out;

        for (int ch = 0; ch < kNumChannels; ++ch)
            if (player.hasChainPlugins (ch))
                out.push_back (ch);

        return out;
    }

    // No modo "com plugins" o probe sai na saída do próprio canal da cadeia
    // (mapeamento 1:1 do loop ao vivo), então o combo de saída vira o seletor
    // de canal da cadeia.
    void updateChainMode()
    {
        const bool chain = chainToggle.getToggleState();

        outLabel.setText (chain ? juce::String::fromUTF8 ("Canal da cadeia (plugins → saída)")
                                : juce::String::fromUTF8 ("Saída (envia o sinal)"),
                          juce::dontSendNotification);
    }

    // Ao marcar "Incluir plugins": acha os canais com plugin, já seleciona o
    // primeiro como canal da cadeia e mostra quais estão disponíveis. Evita o
    // usuário ter que adivinhar qual canal escolher.
    void onChainToggled()
    {
        updateChainMode();

        if (! chainToggle.getToggleState())
            return;

        const auto withPlugins = channelsWithPlugins();

        if (withPlugins.empty())
        {
            setStatus (juce::String::fromUTF8 ("Nenhum canal tem plugins carregados. "
                                               "Insira um plugin num canal e marque de novo."),
                       MixerTheme::amber);
            return;
        }

        // Só troca o canal da cadeia se o atual NÃO tem plugin — não sobrescreve
        // uma escolha válida do usuário (e não mexe na entrada).
        const int currentIdx = outBox.getSelectedItemIndex();
        const bool currentHas = currentIdx >= 0 && player.hasChainPlugins (currentIdx);

        if (! currentHas)
            outBox.setSelectedId (withPlugins.front() + 1, juce::dontSendNotification);   // id = índice+1

        juce::String names;

        for (int c : withPlugins)
        {
            if (! names.isEmpty())
                names << ", ";

            names << juce::String (c + 1);
        }

        const int sel = outBox.getSelectedItemIndex() + 1;

        setStatus (juce::String::fromUTF8 ("Canal da cadeia: ") + juce::String (sel)
                   + juce::String::fromUTF8 ("  |  com plugin: ") + names
                   + juce::String::fromUTF8 (". O probe sai na saída desse canal — cable até a entrada."),
                   MixerTheme::focus);
    }

    void startMeasurement()
    {
        if (isTimerRunning())
            return;

        if ((isBusy && isBusy()) || player.isPlaying())
        {
            setStatus (juce::String::fromUTF8 ("Pare a reprodução e a gravação antes de medir a latência."),
                       MixerTheme::amber);
            return;
        }

        auto* dev = deviceManager.getCurrentAudioDevice();

        if (dev == nullptr || player.getSampleRate() <= 0.0)
        {
            setStatus (juce::String::fromUTF8 ("O dispositivo de áudio não está aberto."), MixerTheme::amber);
            return;
        }

        const int outIdx = outBox.getSelectedItemIndex();
        const int inIdx  = inBox.getSelectedItemIndex();

        if (outIdx < 0 || inIdx < 0)
        {
            setStatus (juce::String::fromUTF8 ("Escolha a saída e a entrada."), MixerTheme::amber);
            return;
        }

        // Lembra a seleção: persiste entre aberturas do diálogo.
        settings.loopbackOutCh = outBox.getSelectedId();
        settings.loopbackInCh  = inBox.getSelectedId();
        settings.save();

        const bool chainMode = chainToggle.getToggleState();
        const int chainCh = chainMode ? outIdx : -1;   // probe atravessa a cadeia deste canal

        if (chainMode && ! player.hasChainPlugins (chainCh))
        {
            setStatus (juce::String::fromUTF8 ("O canal da cadeia não tem plugins. Carregue um plugin "
                                               "nesse canal ou desmarque \"Incluir plugins\"."),
                       MixerTheme::amber);
            return;
        }

        if (! player.startLoopbackProbe (outIdx, inIdx, chainCh))
        {
            setStatus (juce::String::fromUTF8 ("Não foi possível iniciar o teste. Tente novamente em instantes."),
                       MixerTheme::amber);
            return;
        }

        setControlsEnabled (false);
        meterActive = true;
        meterLevel = 0.0f;
        deadlineMs = juce::Time::getMillisecondCounter() + 8000;
        setStatus (chainMode
                       ? juce::String::fromUTF8 ("Medindo COM plugins na cadeia do canal ")
                             + juce::String (outIdx + 1) + "..."
                       : juce::String::fromUTF8 ("Medindo... sinal curto enviado na saída ")
                             + juce::String (outIdx + 1) + juce::String::fromUTF8 (" e captura na entrada ")
                             + juce::String (inIdx + 1) + ".",
                   MixerTheme::focus);
        startTimerHz (20);
        repaint();
    }

    // Lê o pico de retorno do Player e atualiza o medidor + texto. Chamado a
    // cada tick durante a medição; mostra na hora se o cabo/roteamento funciona.
    void updateSignalMeter()
    {
        meterLevel = player.getLoopbackInputLevel();

        const bool strong = meterLevel >= 0.01f;   // ~ -40 dBFS
        juce::String text;

        if (meterLevel <= 0.0f)
            text = juce::String::fromUTF8 ("Medidor de retorno: AGUARDANDO sinal... (nenhum pico ainda)");
        else
        {
            const double db = 20.0 * std::log10 ((double) meterLevel);
            text = juce::String::fromUTF8 ("Medidor de retorno: pico ")
                   + juce::String (db, 1) + " dB"
                   + (strong ? juce::String::fromUTF8 ("  — sinal OK")
                             : juce::String::fromUTF8 ("  — muito fraco"));
        }

        signalLabel.setText (text, juce::dontSendNotification);
        signalLabel.setColour (juce::Label::textColourId,
                               strong ? MixerTheme::ledOn
                                      : (meterLevel > 0.0f ? MixerTheme::amber : MixerTheme::textSecondary));
        repaint();
    }

    void timerCallback() override
    {
        std::vector<float> capture;

        if (player.pollLoopbackCapture (capture))
        {
            meterActive = false;
            stopTimer();
            finishMeasurement (capture);
            return;
        }

        updateSignalMeter();

        if (juce::Time::getMillisecondCounter() > deadlineMs)
        {
            meterActive = false;
            stopTimer();
            player.cancelLoopbackProbe();
            setControlsEnabled (true);

            const bool sawSignal = meterLevel >= 0.01f;
            setStatus (juce::String::fromUTF8 (
                           sawSignal
                               ? "Tempo esgotado: houve retorno, mas o sinal não foi correlacionado. "
                                 "Reforce o cabo e tente de novo."
                               : "Tempo esgotado: NENHUM sinal de retorno chegou (medidor zerado). "
                                 "Confira o cabo (saída -> entrada) e o roteamento USB da mesa."),
                       MixerTheme::amber);
            repaint();
        }
    }

    void finishMeasurement (const std::vector<float>& capture)
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        const double sr = dev != nullptr ? dev->getCurrentSampleRate() : 0.0;

        if (dev == nullptr || sr <= 0.0 || capture.empty())
        {
            setControlsEnabled (true);
            setStatus (juce::String::fromUTF8 ("Dispositivo de áudio fechado durante a medição."), MixerTheme::amber);
            return;
        }

        const auto probe = player.getLoopbackProbeSignal();
        const auto result = LatencyTools::Loopback::findDelay (probe.data(), (int) probe.size(),
                                                               capture.data(), (int) capture.size(),
                                                               player.getLoopbackMaxLagSamples(), sr);

        setControlsEnabled (true);

        if (! result.valid)
        {
            // Diagnóstico: mostra o melhor pico encontrado (confiança + atraso),
            // pois isso diferencia "cabo errado" de "plugin distorceu o sinal".
            const int pct = juce::roundToInt (result.confidence * 100.0);

            setStatus (juce::String::fromUTF8 ("Sinal não confirmado. Melhor pico: ")
                       + juce::String (pct) + "% no atraso de "
                       + LatencyTools::formatMs (result.delayMs) + " ms. "
                       + juce::String::fromUTF8 ("Confira o cabo (saída -> entrada); se o plugin for de "
                                                 "dinâmica/lookahead, ele pode estar distorcendo o sinal de teste."),
                       MixerTheme::amber);
            return;
        }

        const double estimatedMs = LatencyTools::samplesToMs (juce::jmax (0, dev->getInputLatencyInSamples())
                                                                + juce::jmax (0, dev->getOutputLatencyInSamples()), sr);
        const double measuredMs = result.delayMs;
        const juce::String devName = dev->getName();

        // Calibração = parte NÃO declarada do atraso. No modo "com plugins" o
        // medido inclui a cadeia, então subtraímos a latência DECLARADA dela —
        // senão os plugins seriam contados duas vezes no chip do rodapé (que já
        // soma a pior cadeia declarada).
        const bool chainMode = chainToggle.getToggleState();
        const double chainMs = chainMode ? player.chainLatencyMs (outBox.getSelectedItemIndex()) : 0.0;
        const double deltaMs = measuredMs - estimatedMs - chainMs;

        settings.loopbackDeviceName = devName;
        settings.loopbackOffsetMs = deltaMs;
        settings.loopbackMeasuredMs = measuredMs;

        if (onCalibrationChanged)
            onCalibrationChanged();

        refreshCalibrationLabel();

        // Tela simplificada: só o TOTAL, colorido pelo grau IEM. O detalhe
        // (delta, calibração) continua salvo e visível no calLabel embaixo.
        const auto good = LatencyTools::gradeForMs (measuredMs);
        const juce::Colour colour = good == LatencyTools::Grade::Good ? MixerTheme::ledOn
                                   : good == LatencyTools::Grade::Caution ? MixerTheme::amber
                                                                          : MixerTheme::danger;

        const juce::String s = (chainMode
                                    ? juce::String::fromUTF8 ("TOTAL AO VIVO (com plugins): ")
                                    : juce::String::fromUTF8 ("TOTAL (interface): "))
                               + LatencyTools::formatMs (measuredMs) + " ms";

        setStatus (s, colour);
    }

    Player& player;
    juce::AudioDeviceManager& deviceManager;
    AppSettings& settings;

    juce::Label titleLabel, infoLabel, outLabel, inLabel, resultLabel, calLabel, signalLabel;
    juce::ComboBox outBox, inBox;
    juce::TextButton startButton, clearButton, closeButton;
    juce::ToggleButton chainToggle;   // medir atravessando a cadeia de plugins

    juce::uint32 deadlineMs = 0;
    bool meterActive = false;          // medidor ao vivo durante a medição
    float meterLevel = 0.0f;           // pico de retorno (0..1) lido do Player
    juce::Rectangle<int> meterRect;    // barra pintada em paint()

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopbackDialogComponent)
};
