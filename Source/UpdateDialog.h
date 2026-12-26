#pragma once

#include "Utf8Trans.h"
#include "MixerTheme.h"

// Janela "Atualização disponível": oferece a atualização e, ao clicar em
// Instalar, mostra a barra de progresso do download — tudo na MESMA janela.
class UpdateDialogComponent : public juce::Component
{
public:
    std::function<void()> onInstall;   // clique em "Instalar"
    std::function<void()> onSkip;      // clique em "Depois"/fechar

    UpdateDialogComponent (const juce::String& version,
                           const juce::String& notes,
                           const juce::String& sizeText)
    {
        auto setupLabel = [this] (juce::Label& l, const juce::String& text,
                                  float size, juce::Colour colour, bool bold)
        {
            l.setText (text, juce::dontSendNotification);
            l.setFont (juce::Font (size, bold ? juce::Font::bold : juce::Font::plain));
            l.setColour (juce::Label::textColourId, colour);
            l.setJustificationType (juce::Justification::topLeft);
            l.setMinimumHorizontalScale (0.8f);
            addAndMakeVisible (l);
        };

        setupLabel (titleLabel, juce::String::fromUTF8 ("Atualização disponível"), 16.0f,
                    MixerTheme::textPrimary, true);
        setupLabel (versionLabel, juce::String::fromUTF8 ("Nova versão: ") + version, 13.0f,
                    MixerTheme::focus, true);
        setupLabel (notesLabel, notes, 12.0f, MixerTheme::textSecondary, false);
        setupLabel (sizeLabel, sizeText, 11.5f, MixerTheme::textTertiary, false);

        statusLabel.setFont (juce::Font (11.5f));
        statusLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        statusLabel.setJustificationType (juce::Justification::centredLeft);
        statusLabel.setText (juce::String::fromUTF8 ("Baixar e instalar agora? O app vai fechar e reabrir."),
                             juce::dontSendNotification);
        addAndMakeVisible (statusLabel);

        progressBar.setPercentageDisplay (true);
        progressBar.setVisible (false);
        progressBar.setColour (juce::ProgressBar::backgroundColourId, MixerTheme::well);
        progressBar.setColour (juce::ProgressBar::foregroundColourId, MixerTheme::focus);
        addAndMakeVisible (progressBar);

        auto setupButton = [this] (juce::TextButton& b, const juce::String& text,
                                   juce::Colour bg, juce::Colour fg)
        {
            b.setButtonText (text);
            b.setColour (juce::TextButton::buttonColourId, bg);
            b.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
            b.setColour (juce::TextButton::textColourOffId, fg);
            b.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
            addAndMakeVisible (b);
        };

        setupButton (installButton, juce::String::fromUTF8 ("Instalar"), MixerTheme::interactive, MixerTheme::textPrimary);
        setupButton (skipButton, juce::String::fromUTF8 ("Depois"), MixerTheme::surface, MixerTheme::textSecondary);

        installButton.onClick = [this] { if (onInstall) onInstall(); };
        skipButton.onClick   = [this] { if (onSkip) onSkip(); };

        setSize (480, 340);
    }

    void paint (juce::Graphics& g) override { g.fillAll (MixerTheme::panel); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 14);

        titleLabel.setBounds (r.removeFromTop (24));
        r.removeFromTop (4);
        versionLabel.setBounds (r.removeFromTop (20));
        r.removeFromTop (8);

        auto buttons = r.removeFromBottom (30);
        installButton.setBounds (buttons.removeFromRight (110));
        buttons.removeFromRight (8);
        skipButton.setBounds (buttons.removeFromRight (90));
        r.removeFromBottom (8);

        progressBar.setBounds (r.removeFromBottom (20));
        r.removeFromBottom (6);
        statusLabel.setBounds (r.removeFromBottom (20));
        r.removeFromBottom (6);
        sizeLabel.setBounds (r.removeFromBottom (18));
        r.removeFromBottom (8);

        notesLabel.setBounds (r);
    }

    // O download começou: desabilita os botões e mostra a barra.
    void beginDownload()
    {
        installButton.setEnabled (false);
        skipButton.setEnabled (false);
        progressValue = 0.0;
        progressBar.setVisible (true);
        statusLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        statusLabel.setText (juce::String::fromUTF8 ("Baixando atualização... 0%"), juce::dontSendNotification);
        progressBar.repaint();
        repaint();
    }

    void setProgress (double p)
    {
        progressValue = juce::jlimit (0.0, 1.0, p);
        statusLabel.setText (juce::String::fromUTF8 ("Baixando atualização... ")
                                 + juce::String (juce::roundToInt (p * 100.0)) + "%",
                             juce::dontSendNotification);
        progressBar.repaint();
    }

    void setError (const juce::String& message)
    {
        statusLabel.setColour (juce::Label::textColourId, MixerTheme::danger);
        statusLabel.setText (message, juce::dontSendNotification);
        installButton.setEnabled (true);
        skipButton.setEnabled (true);
    }

private:
    juce::Label titleLabel, versionLabel, notesLabel, sizeLabel, statusLabel;
    juce::TextButton installButton, skipButton;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateDialogComponent)
};
