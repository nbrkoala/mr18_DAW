#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <qrcodegen.hpp>
#include <memory>
#include <utility>

// ============================================================================
// Janela "Conectar - Modo Show" (extraída de Main.cpp): QR Code automático
// para `http://<ip>/show` + URL/copiar. O wiring de abertura fica no Main.cpp
// via WindowWiring.
// ============================================================================

class QrCodeComponent : public juce::Component
{
public:
    explicit QrCodeComponent (juce::String textToEncode) { setUrl (std::move (textToEncode)); }

    void setUrl (const juce::String& textToEncode)
    {
        qr = std::make_unique<qrcodegen::QrCode> (
            qrcodegen::QrCode::encodeText (textToEncode.toRawUTF8(), qrcodegen::QrCode::Ecc::MEDIUM));
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::white);

        if (qr == nullptr) return;

        const int modules = qr->getSize();
        const int quietZone = 4;
        const int total = modules + quietZone * 2;
        const float scale = (float) juce::jmin (getWidth(), getHeight()) / (float) total;
        const float ox = ((float) getWidth() - scale * (float) modules) / 2.0f;
        const float oy = ((float) getHeight() - scale * (float) modules) / 2.0f;

        g.setColour (juce::Colours::black);

        for (int y = 0; y < modules; ++y)
            for (int x = 0; x < modules; ++x)
                if (qr->getModule (x, y))
                    g.fillRect (ox + (float) x * scale, oy + (float) y * scale, scale + 0.5f, scale + 0.5f);
    }

private:
    std::unique_ptr<qrcodegen::QrCode> qr;
};

class RemoteConnectComponent : public juce::Component
{
public:
    explicit RemoteConnectComponent (const juce::String& urlIn)
        : qr (urlIn), url (urlIn)
    {
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        title.setText (juce::String::fromUTF8 ("Conectar no navegador"), juce::dontSendNotification);
        title.setColour (juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible (title);

        urlLabel.setText (url, juce::dontSendNotification);
        urlLabel.setFont (juce::Font (18.0f, juce::Font::bold));
        urlLabel.setColour (juce::Label::textColourId, juce::Colour (0xffffc540));
        urlLabel.setJustificationType (juce::Justification::centredLeft);
        urlLabel.setMinimumHorizontalScale (0.65f);
        urlLabel.setTooltip (url);
        addAndMakeVisible (urlLabel);

        hint.setText (juce::String::fromUTF8 ("Mesma rede • mesma Wi-Fi • abra no navegador"), juce::dontSendNotification);
        hint.setFont (juce::Font (12.0f));
        hint.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.68f));
        addAndMakeVisible (hint);

        copyButton.setButtonText (juce::String::fromUTF8 ("Copiar URL"));
        copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (url); };
        addAndMakeVisible (copyButton);

        addAndMakeVisible (qr);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        title.setBounds (r.removeFromTop (28));
        r.removeFromTop (6);
        hint.setBounds (r.removeFromTop (20));
        r.removeFromTop (8);

        auto row = r.removeFromTop (36);
        copyButton.setBounds (row.removeFromRight (120).reduced (0, 4));
        row.removeFromRight (8);
        urlLabel.setBounds (row);
        r.removeFromTop (8);

        const int qrSize = juce::jmin (r.getWidth(), r.getHeight());
        qr.setBounds (r.removeFromTop (qrSize).withSizeKeepingCentre (qrSize, qrSize));
    }

private:
    QrCodeComponent qr;
    juce::String url;
    juce::Label title, urlLabel, hint;
    juce::TextButton copyButton;
};
