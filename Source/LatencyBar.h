#pragma once

#include "MixerTheme.h"
#include "LatencyTools.h"

// ============================================================================
// Modo Latência / IEM — rodapé de status (Gravação e Mixer).
//
// Mostra:
//  - chip colorido com a latência estimada do caminho principal
//    (verde <=5 ms, âmbar 5-10 ms, vermelho >10 ms — referência IEM Shure);
//  - detalhe por caminho: buffer, saída, entrada, pior cadeia de plugins
//    (canais em paralelo = máximo, nunca soma), ao vivo e reprodução;
//  - contador de xruns desde o último play, com aviso âmbar e botão Zerar;
//  - seletor rápido de buffer (32/64/128/256/512) com ms @ taxa atual;
//  - botão "Medir..." (abre o teste de loopback; o Main é dono do diálogo).
//
// Thread-safety: tudo aqui roda na message thread; o Main chama update() no
// timer (10 Hz) com valores lidos do device (getXRunCount/get*LatencyInSamples)
// e do Player (atomics/trava curta). Nada de I/O de disco ou bloqueio de áudio.
// ============================================================================
class LatencyBar : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    std::function<void (int)> onBufferSelected;   // amostras escolhidas no combo
    std::function<void()> onResetXruns;
    std::function<void()> onMeasureRequested;
    std::function<void()> onInRoutingRequested;   // abre o painel In/Out (estilo X AIR Edit)

    LatencyBar()
    {
        for (int i = 0; i < LatencyTools::kNumBufferChoices; ++i)
            bufferBox.addItem (LatencyTools::bufferChoiceLabel (LatencyTools::kBufferChoices[i], 48000.0),
                               LatencyTools::kBufferChoices[i]);

        bufferBox.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
        bufferBox.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
        bufferBox.setColour (juce::ComboBox::outlineColourId, MixerTheme::border);
        bufferBox.setColour (juce::ComboBox::focusedOutlineColourId, MixerTheme::focus);
        bufferBox.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
        bufferBox.setTooltip (juce::String::fromUTF8 (
            "Buffer de áudio (amostras e ms na taxa atual). Recomendado para IEM: 64-128 @ 48 kHz.\n"
            "Trocar reinicia o dispositivo de áudio; evite durante o show."));
        bufferBox.onChange = [this]
        {
            if (updating || bufferBox.getSelectedId() <= 0)
                return;

            if (onBufferSelected)
                onBufferSelected (bufferBox.getSelectedId());
        };
        addAndMakeVisible (bufferBox);

        resetButton.setButtonText (juce::String::fromUTF8 ("Zerar xruns"));
        resetButton.setTooltip (juce::String::fromUTF8 ("Zera o contador de xruns (falhas de buffer) a partir de agora"));
        resetButton.setColour (juce::TextButton::buttonColourId, MixerTheme::surface);
        resetButton.setColour (juce::TextButton::buttonOnColourId, MixerTheme::interactive);
        resetButton.setColour (juce::TextButton::textColourOffId, MixerTheme::textSecondary);
        resetButton.setColour (juce::TextButton::textColourOnId, MixerTheme::textPrimary);
        resetButton.onClick = [this] { if (onResetXruns) onResetXruns(); };
        resetButton.setEnabled (false);
        addAndMakeVisible (resetButton);

        measureButton.setButtonText (juce::String::fromUTF8 ("Medir..."));
        measureButton.setTooltip (juce::String::fromUTF8 (
            "Mede a latência real por loopback (cabo XLR de uma saída para uma entrada da MR18).\n"
            "No diálogo escolha o IO de Saída (Output USB), o Destino físico (Main LR, Bus, Aux ou Ch Direct) "
            "e o Input (Return), veja o resumo da rota ativa (In/Out) e o aviso quando a rota divergir; "
            "se quiser, inclua a cadeia de plugins no total."));
        measureButton.setColour (juce::TextButton::buttonColourId, MixerTheme::interactive);
        measureButton.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        measureButton.setColour (juce::TextButton::textColourOffId, MixerTheme::textPrimary);
        measureButton.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        measureButton.onClick = [this] { if (onMeasureRequested) onMeasureRequested(); };
        addAndMakeVisible (measureButton);

        // Atalho para o roteamento In/Out (estilo X AIR Edit), visível no Mixer.
        routingButton.setButtonText (juce::String::fromUTF8 ("In/Out"));
        routingButton.setTooltip (juce::String::fromUTF8 (
            "Abre o painel de roteamento In/Out (Input, USB Returns, USB Sends, Ultranet, Aux Out, Main Out), "
            "com indicador OSC por aba (Synced/Stale/Local-only). O estado vivo alimenta o resumo da rota ativa "
            "no diálogo de medição de latência."));
        routingButton.setColour (juce::TextButton::buttonColourId, MixerTheme::interactive);
        routingButton.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        routingButton.setColour (juce::TextButton::textColourOffId, MixerTheme::textPrimary);
        routingButton.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        routingButton.onClick = [this] { if (onInRoutingRequested) onInRoutingRequested(); };
        addAndMakeVisible (routingButton);
    }

    // Valores já calculados pelo Main (ver LatencyTools::computeEstimate).
    // `healthIn` traz a telemetria não-bloqueante lida do DryRecorder (dropouts,
    // lacunas de callback e silêncio na gravação); xrunsIn é o driver.
    void update (const LatencyTools::LatencyEstimate& estimateIn, int xrunsIn,
                 const LatencyTools::AudioHealth& healthIn = {})
    {
        est = estimateIn;
        xruns = juce::jmax (0, xrunsIn);
        health = healthIn;
        health.xruns = xruns;

        const double sr = est.valid && est.sampleRate > 0.0 ? est.sampleRate : 48000.0;

        if (std::abs (sr - lastBoxRate) > 0.5)
        {
            lastBoxRate = sr;

            for (int i = 0; i < LatencyTools::kNumBufferChoices; ++i)
                bufferBox.changeItemText (LatencyTools::kBufferChoices[i],
                                          LatencyTools::bufferChoiceLabel (LatencyTools::kBufferChoices[i], sr));
        }

        // Não mexe no combo com o menu aberto (o usuário está escolhendo).
        if (! bufferBox.isPopupActive())
        {
            updating = true;

            if (est.valid && est.bufferSize > 0)
            {
                const int id = est.bufferSize;

                if (bufferBox.indexOfItemId (id) < 0)
                    bufferBox.addItem (LatencyTools::bufferChoiceLabel (id, sr), id);

                bufferBox.setSelectedId (id, juce::dontSendNotification);
                bufferBox.setEnabled (true);
            }
            else
            {
                bufferBox.setEnabled (false);
            }

            updating = false;
        }

        resetButton.setEnabled (xruns > 0 || health.dropouts > 0 || health.callbackXruns > 0
                                || health.longestSilenceSeconds > 0.0);
        measureButton.setEnabled (est.valid);
        setTooltip (LatencyTools::tooltipText (est) + LatencyTools::audioHealthTooltip (health));
        repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 3);

        measureButton.setBounds (r.removeFromRight (76));
        r.removeFromRight (4);
        routingButton.setBounds (r.removeFromRight (64));
        r.removeFromRight (4);
        resetButton.setBounds (r.removeFromRight (76));
        r.removeFromRight (10);

        bufLabelArea = r.removeFromRight (34);
        bufferBox.setBounds (r.removeFromRight (140));
        r.removeFromRight (6);

        chipArea = r.removeFromLeft (112);
        r.removeFromLeft (8);
        detailArea = r;
    }

    void paint (juce::Graphics& g) override
    {
        const auto full = getLocalBounds();
        g.setColour (MixerTheme::panel);
        g.fillRect (full);
        g.setColour (MixerTheme::borderSubtle);
        g.drawHorizontalLine (0, 0.0f, (float) full.getWidth());

        // ---- chip colorido ----
        auto chip = chipArea.toFloat().reduced (0.0f, 4.0f);
        const bool valid = est.valid;
        const auto grade = LatencyTools::chipGrade (est);
        const juce::Colour accent = ! valid ? MixerTheme::textTertiary
                                    : grade == LatencyTools::Grade::Good ? MixerTheme::ledOn
                                    : grade == LatencyTools::Grade::Caution ? MixerTheme::amber
                                                                            : MixerTheme::danger;

        if (chip.getWidth() > 8.0f)
        {
            g.setColour (accent.withAlpha (valid ? 0.16f : 0.06f));
            g.fillRoundedRectangle (chip, 4.0f);
            g.setColour (accent.withAlpha (valid ? 0.55f : 0.25f));
            g.drawRoundedRectangle (chip.reduced (0.5f), 4.0f, 1.0f);
            g.setColour (accent);
            g.fillEllipse (chip.getX() + 8.0f, chip.getCentreY() - 3.0f, 6.0f, 6.0f);
            g.setFont (MixerTheme::monoFont (11.0f, true));
            g.drawText (LatencyTools::chipHeadline (est), chip.withTrimmedLeft (19.0f).toNearestInt(),
                        juce::Justification::centredLeft, false);
        }

        // ---- detalhe + aviso de xruns ----
        auto detail = detailArea;

        if (detail.getWidth() <= 8)
            return;

        const auto warning = LatencyTools::audioWarningText (health, est.bufferSize);

        if (warning.isNotEmpty())
        {
            const bool hardFail = health.effectiveXruns() > 0 || health.dropouts > 0;
            const juce::Font wf = MixerTheme::monoFont (10.5f, true);
            const int ww = juce::jmin (detail.getWidth() / 2,
                                       juce::roundToInt (wf.getStringWidthFloat (warning)) + 4);
            auto wArea = detail.removeFromRight (ww);
            g.setColour (hardFail ? MixerTheme::amber : MixerTheme::danger);
            g.setFont (wf);
            g.drawText (warning, wArea, juce::Justification::centredRight, false);
            detail.removeFromRight (10);
        }

        g.setColour (valid ? MixerTheme::textSecondary : MixerTheme::textTertiary);
        g.setFont (MixerTheme::monoFont (10.5f, false));
        g.drawFittedText (LatencyTools::detailText (est), detail, juce::Justification::centredLeft, 1, 0.72f);

        if (bufLabelArea.getWidth() > 0)
        {
            g.setColour (MixerTheme::textTertiary);
            g.setFont (MixerTheme::uiFont (10.0f));
            g.drawText ("buffer", bufLabelArea, juce::Justification::centredRight, false);
        }
    }

private:
    LatencyTools::LatencyEstimate est;
    LatencyTools::AudioHealth health;
    int xruns = 0;
    double lastBoxRate = 0.0;
    bool updating = false;

    juce::ComboBox bufferBox;
    juce::TextButton resetButton, measureButton, routingButton;
    juce::Rectangle<int> chipArea, detailArea, bufLabelArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LatencyBar)
};
