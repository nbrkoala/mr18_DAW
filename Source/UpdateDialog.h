#pragma once

#include "Utf8Trans.h"
#include "MixerTheme.h"

// Janela "Atualização disponível": oferece a atualização, mostra o changelog
// (o que muda da versão instalada para a nova) numa área rolável e, ao clicar
// em Instalar, a barra de progresso — tudo na MESMA janela.
class UpdateDialogComponent : public juce::Component
{
public:
    std::function<void()> onInstall;   // clique em "Instalar"
    std::function<void()> onSkip;      // clique em "Depois"/fechar

    UpdateDialogComponent (const juce::String& version,
                           const juce::String& body,
                           const juce::String& sizeText)
    {
        titleLabel.setText (juce::String::fromUTF8 ("Atualização disponível"), juce::dontSendNotification);
        titleLabel.setFont (juce::Font (16.0f, juce::Font::bold));
        titleLabel.setColour (juce::Label::textColourId, MixerTheme::textPrimary);
        addAndMakeVisible (titleLabel);

        versionLabel.setText (juce::String::fromUTF8 ("Nova versão: ") + version, juce::dontSendNotification);
        versionLabel.setFont (juce::Font (13.0f, juce::Font::bold));
        versionLabel.setColour (juce::Label::textColourId, MixerTheme::focus);
        versionLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (versionLabel);

        // Corpo (changelog ou notas): TextEditor read-only e rolável. O usuário
        // pode até selecionar/copiar o texto, mas não editar.
        changelogEditor.setReadOnly (true);
        changelogEditor.setMultiLine (true, false);
        changelogEditor.setScrollbarsShown (true);   // rolagem quando o texto passa
        changelogEditor.setCaretVisible (false);
        changelogEditor.setFont (juce::Font (12.0f));
        changelogEditor.setColour (juce::TextEditor::textColourId, MixerTheme::textSecondary);
        changelogEditor.setColour (juce::TextEditor::backgroundColourId, MixerTheme::well);
        changelogEditor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        changelogEditor.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        changelogEditor.setText (body);
        addAndMakeVisible (changelogEditor);

        sizeLabel.setText (sizeText, juce::dontSendNotification);
        sizeLabel.setFont (juce::Font (11.5f));
        sizeLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);
        sizeLabel.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (sizeLabel);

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

        installButton.setButtonText (juce::String::fromUTF8 ("Instalar"));
        installButton.setColour (juce::TextButton::buttonColourId, MixerTheme::interactive);
        installButton.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        installButton.setColour (juce::TextButton::textColourOffId, MixerTheme::textPrimary);
        installButton.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        addAndMakeVisible (installButton);

        skipButton.setButtonText (juce::String::fromUTF8 ("Depois"));
        skipButton.setColour (juce::TextButton::buttonColourId, MixerTheme::surface);
        skipButton.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        skipButton.setColour (juce::TextButton::textColourOffId, MixerTheme::textSecondary);
        skipButton.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        addAndMakeVisible (skipButton);

        installButton.onClick = [this] { if (onInstall) onInstall(); };
        skipButton.onClick   = [this] { if (onSkip) onSkip(); };

        setSize (520, 480);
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
        r.removeFromTop (8);

        changelogEditor.setBounds (r);   // área central rolável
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
    juce::Label titleLabel, versionLabel, sizeLabel, statusLabel;
    juce::TextEditor changelogEditor;
    juce::TextButton installButton, skipButton;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateDialogComponent)
};
