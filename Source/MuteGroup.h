#pragma once

inline constexpr int kNumMuteGroups = 4;   // Mute Groups 1..4

#include "Utf8Trans.h"
#include "Session.h"

// Botão de grupo de mute: clique = liga/desliga; clique+segurar = abre editor de canais.
class MuteGroupButton : public TextButton, private Timer
{
public:
    std::function<void (int)> onToggle;   // group
    std::function<void (int)> onHold;     // group
    int group = 0;
    bool holdFired = false;

    MuteGroupButton (int g, const String& text) : TextButton (text), group (g)
    {
        setClickingTogglesState (false);   // controlamos o estado manualmente
        setColour (buttonOnColourId, Colour (0xffe02020));   // ativo = vermelho forte
        setColour (buttonColourId,   Colour (0xff5a1f1f));   // inativo = vermelho escuro discreto
        onClick = [this] { if (! holdFired && onToggle) onToggle (group); };
    }

    void mouseDown (const MouseEvent& e) override
    {
        TextButton::mouseDown (e);
        holdFired = false;
        startTimer (500);
    }

    void mouseUp (const MouseEvent& e) override
    {
        stopTimer();
        TextButton::mouseUp (e);   // pode chamar onClick
    }

    void timerCallback() override
    {
        stopTimer();
        holdFired = true;
        if (onHold) onHold (group);
    }
};

// Canais com nomes; seleção. Bus/DCA/FX removidos. 4 mutes nativos /config/mute/1..4.
class MuteGroupEditor : public DocumentWindow
{
public:
    MuteGroupEditor (int groupIndex, Session& s, std::array<bool, kNumChannels>& members, std::function<void()> onChanged)
        : DocumentWindow (TRANS ("Grupo de mute") + " " + String (groupIndex + 1),
                          Colour (0xff323e44), DocumentWindow::closeButton),
          session (s), membersRef (members), onChangedCb (std::move (onChanged))
    {
        const int colW = 240;
        const int h = 12 + kNumChannels * 26 + 8;

        auto* content = new Component();
        content->setSize (colW, h);

        // ---- Coluna 1: canais com nomes ----
        int y = 6;
        for (int i = 0; i < kNumChannels; ++i)
        {
            const String nm = session[i].name.isNotEmpty() ? session[i].name : (TRANS ("Canal") + " " + String (i + 1));
            auto* t = new ToggleButton (String (i + 1) + juce::String::fromUTF8 (" · ") + nm);
            t->setToggleState (membersRef[(size_t) i], dontSendNotification);
            t->setBounds (8, y, colW - 12, 22);
            t->onClick = [this, t, i]
            {
                membersRef[(size_t) i] = t->getToggleState();
                if (onChangedCb) onChangedCb();
            };
            content->addAndMakeVisible (t);
            owned.add (t);
            y += 26;
        }

        setContentOwned (content, true);
        centreWithSize (content->getWidth(), content->getHeight() + 32);
        setResizable (false, false);
        setUsingNativeTitleBar (true);
        setVisible (true);
    }

    void closeButtonPressed() override { setVisible (false); }

private:
    Session& session;
    std::array<bool, kNumChannels>& membersRef;
    std::function<void()> onChangedCb;
    OwnedArray<ToggleButton> owned;
};
