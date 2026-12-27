#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <map>
#include <utility>
#include <vector>

// ============================================================================
// Janelas de atalhos (extraídas de Main.cpp): captura de tecla e lista
// personalizável. Wiring de abertura fica no Main.cpp via WindowWiring.
// ============================================================================

struct ShortcutDef
{
    int id = 0;
    juce::String name;
    juce::KeyPress defaultKey;
};

// Janela modal que captura a próxima combinação de teclas.
class KeyCaptureWindow : public juce::AlertWindow
{
public:
    KeyCaptureWindow (const juce::String& actionName,
                      std::function<void (const juce::KeyPress&)> callback)
        : juce::AlertWindow (juce::String::fromUTF8 ("Definir atalho"),
                             juce::String::fromUTF8 ("Pressione a combinação para: ") + actionName,
                             juce::AlertWindow::QuestionIcon),
          onKey (std::move (callback))
    {
        addButton (juce::String::fromUTF8 ("Cancelar"), 0,
                   juce::KeyPress (juce::KeyPress::escapeKey));
        setWantsKeyboardFocus (true);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::escapeKey)
        {
            exitModalState (0);
            return true;
        }

        // Só modificador: continua esperando a tecla principal.
        if (key.getKeyCode() == 0)
            return true;

        if (onKey)
            onKey (key);

        exitModalState (1);
        return true;
    }

    void visibilityChanged() override
    {
        if (isVisible())
            grabKeyboardFocus();
    }

private:
    std::function<void (const juce::KeyPress&)> onKey;
};

// Lista de atalhos: nome + tecla atual; definir / restaurar padrão.
class ShortcutsComponent : public juce::Component, public juce::ListBoxModel
{
public:
    ShortcutsComponent (const std::vector<ShortcutDef>& definitions,
                        std::map<int, juce::KeyPress>& keys,
                        std::function<void()> changed)
        : defs (definitions), shortcuts (keys), onChanged (std::move (changed))
    {
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (26);

        addAndMakeVisible (setButton);
        setButton.setButtonText (juce::String::fromUTF8 ("Definir atalho..."));
        setButton.onClick = [this] { captureSelected(); };

        addAndMakeVisible (resetButton);
        resetButton.setButtonText (juce::String::fromUTF8 ("Restaurar padrão"));
        resetButton.onClick = [this] { resetSelected(); };

        addAndMakeVisible (closeButton);
        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        };
    }

    int getNumRows() override { return (int) defs.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (row < 0 || row >= (int) defs.size())
            return;

        const auto& d = defs[(size_t) row];

        g.fillAll (selected ? juce::Colour (0xff2d4150)
                            : ((row % 2 == 0) ? juce::Colour (0xff1f262b) : juce::Colour (0xff232b31)));

        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (12.0f));
        g.drawText (d.name, 8, 0, width - 190, height, juce::Justification::centredLeft, true);

        const auto it = shortcuts.find (d.id);
        const juce::String keyText = (it != shortcuts.end() && it->second.isValid())
                                        ? it->second.getTextDescription() : juce::String ("-");

        g.setColour (juce::Colour (0xff7fc4ff));
        g.drawText (keyText, width - 178, 0, 170, height, juce::Justification::centredRight, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto buttons = r.removeFromBottom (32);
        r.removeFromBottom (6);
        list.setBounds (r);

        const int w = (buttons.getWidth() - 16) / 3;
        setButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (8);
        resetButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (8);
        closeButton.setBounds (buttons);
    }

private:
    void captureSelected()
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= (int) defs.size())
            return;

        const auto def = defs[(size_t) row];

        juce::Component::SafePointer<ShortcutsComponent> safeThis (this);

        auto* capture = new KeyCaptureWindow (def.name, [safeThis, def] (const juce::KeyPress& key)
        {
            if (safeThis == nullptr)
                return;

            // Conflito: a mesma combinação já está em outra ação.
            int conflictId = 0;
            juce::String conflictName;

            for (const auto& d : safeThis->defs)
            {
                if (d.id == def.id) continue;

                const auto it = safeThis->shortcuts.find (d.id);

                if (it != safeThis->shortcuts.end() && it->second.isValid() && it->second == key)
                {
                    conflictId = d.id;
                    conflictName = d.name;
                    break;
                }
            }

            if (conflictId == 0)
            {
                safeThis->shortcuts[def.id] = key;
                safeThis->list.updateContent();
                safeThis->list.repaint();

                if (safeThis->onChanged)
                    safeThis->onChanged();

                return;
            }

            juce::AlertWindow::showOkCancelBox (juce::AlertWindow::WarningIcon,
                                                juce::String::fromUTF8 ("Atalho em uso"),
                                                juce::String::fromUTF8 ("\"") + key.getTextDescription()
                                                    + juce::String::fromUTF8 ("\" já está em: ") + conflictName
                                                    + juce::String::fromUTF8 ("\nSubstituir?"),
                                                juce::String::fromUTF8 ("Substituir"),
                                                juce::String::fromUTF8 ("Cancelar"),
                                                nullptr,
                juce::ModalCallbackFunction::create ([safeThis, def, key, conflictId] (int result)
                {
                    if (result != 1 || safeThis == nullptr)
                        return;

                    safeThis->shortcuts[conflictId] = juce::KeyPress();   // remove do outro
                    safeThis->shortcuts[def.id] = key;
                    safeThis->list.updateContent();
                    safeThis->list.repaint();

                    if (safeThis->onChanged)
                        safeThis->onChanged();
                }));
        });

        capture->enterModalState (true,
            juce::ModalCallbackFunction::create ([capture] (int) { delete capture; }),
            false);
    }

    void resetSelected()
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= (int) defs.size())
            return;

        const auto& def = defs[(size_t) row];
        shortcuts[def.id] = def.defaultKey;

        list.updateContent();
        list.repaint();

        if (onChanged)
            onChanged();
    }

    const std::vector<ShortcutDef>& defs;
    std::map<int, juce::KeyPress>& shortcuts;
    std::function<void()> onChanged;
    juce::ListBox list;
    juce::TextButton setButton, resetButton, closeButton;
};
