#pragma once

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

class RhythmPickerComponent final : public juce::Component
    {
    public:
        struct RhythmOptionsComponent final : juce::Component
        {
            struct RhythmListModel final : juce::ListBoxModel
            {
                juce::StringArray names;

                int getNumRows() override { return names.size(); }

                void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                                       bool rowIsSelected) override
                {
                    if (rowIsSelected)
                    {
                        g.setColour (juce::Colour (0xffffc540));
                        g.fillRect (0, 0, width, height);
                    }
                    else if (row % 2 == 1)
                    {
                        g.setColour (juce::Colours::white.withAlpha (0.05f));
                        g.fillRect (0, 0, width, height);
                    }

                    g.setColour (rowIsSelected ? juce::Colour (0xff2b2b2b) : juce::Colours::white);
                    g.setFont (juce::Font (12.0f));
                    g.drawText (names[row], 10, 0, width - 16, height, juce::Justification::centredLeft, false);
                }

                void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override
                {
                    if (onDoubleClick) onDoubleClick();
                }

                std::function<void()> onDoubleClick;
            };

            RhythmListModel model;
            juce::ListBox list;
            std::function<void()> onConfirmed;

            explicit RhythmOptionsComponent (int numIn, int denIn)
            {
                auto presetNames = rhythmPresets();
                presetNames.set (0, presetNames[0] + juce::String::fromUTF8 (" (padrão)"));
                model.names = presetNames;
                model.onDoubleClick = [this] { if (onConfirmed) onConfirmed(); };

                list.setModel (&model);
                list.setRowHeight (19);
                list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
                list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
                list.setColour (juce::ListBox::textColourId, juce::Colours::white);
                addAndMakeVisible (list);

                const juce::String current = juce::String (numIn) + "/" + juce::String (denIn);
                int selected = rhythmPresets().indexOf (current);
                if (selected < 0) selected = rhythmPresets().size() - 1;
                list.selectRow (selected, false, juce::dontSendNotification);
                list.scrollToEnsureRowIsOnscreen (selected);

                setSize (240, (int) model.names.size() * 19 + 12);
            }

            int getSelectedRow() const { return list.getSelectedRow(); }

            void resized() override
            {
                list.setBounds (getLocalBounds().reduced (6));

                if (list.getSelectedRow() >= 0)
                    list.scrollToEnsureRowIsOnscreen (list.getSelectedRow());
            }
        };

        static juce::StringArray rhythmPresets()
        {
            juce::StringArray presets {
                "4/4", "3/4", "2/4", "2/2", "4/8",
                "3/8", "6/8", "9/8", "12/8", "5/4",
                "7/4", "5/8", "7/8", "11/8", "3/2",
                "6/4", "9/4", "4/16", "3/16", "1/4",
                "1/8", "1/16"
            };
            presets.add (juce::String::fromUTF8 ("Customizado…"));
            return presets;
        }

        static int readRhythmValue (juce::AlertWindow* raw, const juce::String& name, int fallback)
        {
            if (raw == nullptr) return fallback;
            const juce::String text = raw->getTextEditorContents (name).trim();
            if (text.isEmpty() || ! text.containsOnly ("0123456789")) return fallback;
            return juce::jlimit (1, 32, text.getIntValue());
        }

        juce::Label rhythmLabel { {}, juce::String::fromUTF8 ("Ritmo") };
        juce::TextButton rhythmButton;
        int numerator = 4, denominator = 4;

        RhythmPickerComponent() : RhythmPickerComponent (4, 4) {}
        explicit RhythmPickerComponent (int numeratorIn, int denominatorIn)
        {
            setRhythm (numeratorIn, denominatorIn, false);

            rhythmButton.setClickingTogglesState (false);
            rhythmButton.setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff4a4a4a));
            rhythmButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff5a5a5a));
            rhythmButton.setColour (juce::TextButton::textColourOffId,  juce::Colours::white);
            rhythmButton.setColour (juce::TextButton::textColourOnId,   juce::Colours::white);
            rhythmButton.setTooltip (juce::String::fromUTF8 ("Ritmo; padrão 4/4; clique para escolher"));
            rhythmButton.onClick = [this] { showRhythmOptions(); };

            addAndMakeVisible (rhythmLabel);
            addAndMakeVisible (rhythmButton);
            setSize (260, 30);
            updateButton();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            rhythmLabel.setBounds (r.removeFromLeft (60));
            rhythmButton.setBounds (r);
        }

        void setRhythm (int numeratorIn, int denominatorIn, bool update = true)
        {
            numerator = juce::jlimit (1, 32, numeratorIn);
            denominator = juce::jlimit (1, 32, denominatorIn);
            if (update) updateButton();
        }

        int getNumerator() const { return numerator; }
        int getDenominator() const { return denominator; }
        juce::String value() const { return juce::String (numerator) + "/" + juce::String (denominator); }

    private:
        void updateButton()
        {
            rhythmButton.setButtonText (value());
            rhythmButton.setTooltip (juce::String::fromUTF8 ("Ritmo atual: ") + value()
                                     + juce::String::fromUTF8 ("; padrão 4/4; clique para escolher"));
        }

        void applyPreset (int row)
        {
            const auto presets = rhythmPresets();
            if (row < 0 || row >= presets.size()) return;

            if (row == presets.size() - 1)
            {
                showCustomRhythmDialog();
                return;
            }

            const juce::String chosen = presets[row].trim();
            const int slash = chosen.indexOfChar ('/');
            if (slash <= 0) return;

            const juce::String numText = chosen.substring (0, slash).trim();
            const juce::String denText = chosen.substring (slash + 1).trim();
            if (numText.isEmpty() || denText.isEmpty()) return;

            setRhythm (numText.getIntValue(), denText.getIntValue());
        }

        void showRhythmOptions()
        {
            juce::Component::SafePointer<RhythmPickerComponent> safeThis (this);

            auto* raw = new juce::AlertWindow (
                juce::String::fromUTF8 ("Ritmo"),
                juce::String::fromUTF8 ("Escolha o ritmo. Padrão 4/4; outros padrões e Customizado disponíveis."),
                juce::AlertWindow::NoIcon);

            auto* panel = new RhythmOptionsComponent (numerator, denominator);
            panel->onConfirmed = [raw] { raw->exitModalState (1); };
            raw->addCustomComponent (panel);
            raw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            raw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

            raw->enterModalState (true,
                juce::ModalCallbackFunction::create ([safeThis, raw, panel] (int result)
                {
                    const bool confirmed = result == 1;
                    const int row = panel->getSelectedRow();

                    delete panel;
                    delete raw;

                    if (confirmed && safeThis.getComponent() != nullptr)
                        safeThis->applyPreset (row);
                }),
                false);
        }

        void showCustomRhythmDialog()
        {
            juce::Component::SafePointer<RhythmPickerComponent> safeThis (this);

            auto* raw = new juce::AlertWindow (
                juce::String::fromUTF8 ("Ritmo customizado"),
                juce::String::fromUTF8 ("Numerador e denominador: 1 a 32. Padrão 4/4."),
                juce::AlertWindow::QuestionIcon);

            raw->addTextEditor ("numerator", juce::String (numerator), juce::String::fromUTF8 ("Numerador"), false);
            raw->addTextEditor ("denominator", juce::String (denominator), juce::String::fromUTF8 ("Denominador"), false);
            raw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            raw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

            raw->enterModalState (true,
                juce::ModalCallbackFunction::create ([safeThis, raw] (int result)
                {
                    const bool confirmed = result == 1;
                    int num = 4, den = 4;

                    if (confirmed && safeThis.getComponent() != nullptr)
                    {
                        num = readRhythmValue (raw, "numerator", safeThis->numerator);
                        den = readRhythmValue (raw, "denominator", safeThis->denominator);
                    }

                    delete raw;

                    if (confirmed && safeThis.getComponent() != nullptr)
                        safeThis->setRhythm (num, den);
                }),
                false);
        }
    };
