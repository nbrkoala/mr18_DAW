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
            "2. Ligue um cabo da saída escolhida até a entrada escolhida na MR18 "
            "(use um par livre, ex.: saída 18 -> entrada 18; evite microfones).\n"
            "3. Clique em Iniciar: o app envia um sinal curto e mede o tempo ate ele voltar.\n"
            "O ganho do retorno nao importa. A diferenca entre o medido e o estimado pelo "
            "driver (delta) fica salva como calibracao deste dispositivo."),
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
        r.removeFromTop (10);

        auto buttons = r.removeFromTop (30);
        startButton.setBounds (buttons.removeFromLeft (130));
        buttons.removeFromLeft (8);
        clearButton.setBounds (buttons.removeFromLeft (140));
        auto buttonsRight = buttons;
        closeButton.setBounds (buttonsRight.removeFromRight (84));
        r.removeFromTop (10);

        resultLabel.setBounds (r.removeFromTop (juce::jmax (78, r.getHeight() - 26)));
        calLabel.setBounds (r.removeFromBottom (22));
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

            if (! outs.isEmpty()) outBox.setSelectedId (outs.size(), juce::dontSendNotification);
            if (! ins.isEmpty())  inBox.setSelectedId (ins.size(), juce::dontSendNotification);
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
        clearButton.setEnabled (enabled);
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

        if (! player.startLoopbackProbe (outIdx, inIdx))
        {
            setStatus (juce::String::fromUTF8 ("Não foi possível iniciar o teste. Tente novamente em instantes."),
                       MixerTheme::amber);
            return;
        }

        setControlsEnabled (false);
        deadlineMs = juce::Time::getMillisecondCounter() + 8000;
        setStatus (juce::String::fromUTF8 ("Medindo... sinal curto enviado na saída ")
                       + juce::String (outIdx + 1) + juce::String::fromUTF8 (" e captura na entrada ")
                       + juce::String (inIdx + 1) + ".",
                   MixerTheme::focus);
        startTimerHz (20);
    }

    void timerCallback() override
    {
        std::vector<float> capture;

        if (player.pollLoopbackCapture (capture))
        {
            stopTimer();
            finishMeasurement (capture);
            return;
        }

        if (juce::Time::getMillisecondCounter() > deadlineMs)
        {
            stopTimer();
            player.cancelLoopbackProbe();
            setControlsEnabled (true);
            setStatus (juce::String::fromUTF8 (
                           "Tempo esgotado: nenhum retorno chegou. Confira o cabo, a saída e a entrada escolhidas."),
                       MixerTheme::amber);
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
            setStatus (juce::String::fromUTF8 (
                           "Sinal não detectado. Confira o cabo (saída -> entrada), se as saídas/entradas "
                           "escolhidas estão ativas e se a mesa não está sem sinal nesse par."),
                       MixerTheme::amber);
            return;
        }

        const double estimatedMs = LatencyTools::samplesToMs (juce::jmax (0, dev->getInputLatencyInSamples())
                                                                + juce::jmax (0, dev->getOutputLatencyInSamples()), sr);
        const double measuredMs = result.delayMs;
        const double deltaMs = measuredMs - estimatedMs;
        const juce::String devName = dev->getName();

        settings.loopbackDeviceName = devName;
        settings.loopbackOffsetMs = deltaMs;
        settings.loopbackMeasuredMs = measuredMs;

        if (onCalibrationChanged)
            onCalibrationChanged();

        refreshCalibrationLabel();

        const int pct = juce::roundToInt (result.confidence * 100.0);
        const auto good = LatencyTools::gradeForMs (measuredMs);
        const juce::Colour colour = good == LatencyTools::Grade::Good ? MixerTheme::ledOn
                                   : good == LatencyTools::Grade::Caution ? MixerTheme::amber
                                                                          : MixerTheme::danger;

        juce::String s;
        s << juce::String::fromUTF8 ("Medido (ida e volta): ") << LatencyTools::formatMs (measuredMs) << " ms"
          << juce::String::fromUTF8 ("  |  confiança ") << pct << "%\n"
          << juce::String::fromUTF8 ("Estimado pelo driver (entrada + saída): ") << LatencyTools::formatMs (estimatedMs) << " ms\n"
          << juce::String::fromUTF8 ("Delta (conversor/USB/mesa não declarado): ")
          << (deltaMs >= 0.0 ? "+" : "-") << LatencyTools::formatMs (std::abs (deltaMs)) << " ms\n"
          << juce::String::fromUTF8 ("Atraso detectado: ") << result.delaySamples << juce::String::fromUTF8 (" amostras @ ")
          << juce::String (sr, 0) << " Hz\n"
          << juce::String::fromUTF8 ("Calibração salva para: ") << devName;

        setStatus (s, colour);
    }

    Player& player;
    juce::AudioDeviceManager& deviceManager;
    AppSettings& settings;

    juce::Label titleLabel, infoLabel, outLabel, inLabel, resultLabel, calLabel;
    juce::ComboBox outBox, inBox;
    juce::TextButton startButton, clearButton, closeButton;

    juce::uint32 deadlineMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopbackDialogComponent)
};
