#pragma once

#include "Project.h"
#include "MidiPianoRollEditor.h"
#include "MidiCcCurveEditor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

// Editor simples de eventos MIDI por faixa: lista + inserir/editar/apagar.
// Não altera áudio, CLICK, tempo, região, clipes originais ou mixer.
class MidiEventEditor : public juce::Component,
                        private juce::ListBoxModel
{
public:
    MidiEventEditor (const std::vector<Project::MidiEvent>& eventsIn,
                     int trackIndexIn,
                     int midiChannelIn,
                     double playheadSec,
                     std::function<void (std::vector<Project::MidiEvent>)> onApplyIn)
        : events (eventsIn), trackIndex (trackIndexIn), midiChannel (juce::jlimit (1, 16, midiChannelIn)),
          onApply (std::move (onApplyIn))
    {
        sortEvents();

        title.setText (juce::String::fromUTF8 ("Editor de comandos MIDI"), juce::dontSendNotification);
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        addAndMakeVisible (title);

        list.setModel (this);
        list.setRowHeight (24);
        addAndMakeVisible (list);

        // Comandos output + inserções generated.
        typeBox.addItem ("Note On", 1);
        typeBox.addItem ("Note Off", 2);
        typeBox.addItem ("Control Change", 3);
        typeBox.addItem ("Program Change", 4);
        typeBox.addItem ("Pitch Bend", 5);
        typeBox.addItem ("Channel Pressure", 6);
        typeBox.addItem ("Poly Pressure", 7);
        typeBox.addItem ("SysEx", 8);
        typeBox.addSeparator();
        typeBox.addItem (juce::String::fromUTF8 ("Note + duração"), 100);
        typeBox.addItem ("Bank + Program", 101);
        typeBox.addItem ("NRPN", 102);
        typeBox.addItem ("RPN", 103);
        typeBox.setSelectedId (3, juce::dontSendNotification);
        typeBox.onChange = [this] { updateLabels(); };
        addAndMakeVisible (typeBox);

        timeEditor.setText (juce::String (playheadSec, 6), juce::dontSendNotification);
        timeEditor.setInputRestrictions (0, "0123456789.,");
        timeEditor.setTooltip (juce::String::fromUTF8 ("Tempo absoluto em segundos"));
        addAndMakeVisible (timeEditor);

        channelEditor.setText (juce::String (midiChannel), juce::dontSendNotification);
        channelEditor.setInputRestrictions (2, "0123456789");
        addAndMakeVisible (channelEditor);

        data1Editor.setText ("7", juce::dontSendNotification);
        data1Editor.setInputRestrictions (0, "0123456789.,");
        addAndMakeVisible (data1Editor);

        data2Editor.setText ("127", juce::dontSendNotification);
        data2Editor.setInputRestrictions (0, "0123456789.,");
        addAndMakeVisible (data2Editor);

        extraEditor.setText ("0.25", juce::dontSendNotification);
        extraEditor.setTooltip (juce::String::fromUTF8 ("SysEx hex, duração, etc."));
        addAndMakeVisible (extraEditor);

        addLabel (typeLabel, juce::String::fromUTF8 ("Tipo"));
        addLabel (timeLabel, juce::String::fromUTF8 ("Tempo (s)"));
        addLabel (channelLabel, juce::String::fromUTF8 ("Canal"));
        addLabel (data1Label, "Data1");
        addLabel (data2Label, "Data2");
        addLabel (extraLabel, juce::String::fromUTF8 ("Extra"));

        addButton.setButtonText (juce::String::fromUTF8 ("Adicionar"));
        addButton.onClick = [this] { insertFromForm(); };
        updateButton.setButtonText (juce::String::fromUTF8 ("Atualizar"));
        updateButton.onClick = [this] { updateSelected(); };
        deleteButton.setButtonText (juce::String::fromUTF8 ("Apagar"));
        deleteButton.onClick = [this] { deleteSelected(); };
        clearButton.setButtonText (juce::String::fromUTF8 ("Limpar"));
        clearButton.onClick = [this] { events.clear(); applyEvents(); };
        pianoRollButton.setButtonText (juce::String::fromUTF8 ("Piano roll..."));
        pianoRollButton.onClick = [this] { showPianoRoll(); };
        addAndMakeVisible (pianoRollButton);
        ccCurveButton.setButtonText (juce::String::fromUTF8 ("Curvas CC..."));
        ccCurveButton.onClick = [this] { showCcCurve(); };
        addAndMakeVisible (ccCurveButton);
        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };

        addAndMakeVisible (addButton);
        addAndMakeVisible (updateButton);
        addAndMakeVisible (deleteButton);
        addAndMakeVisible (clearButton);
        addAndMakeVisible (closeButton);

        info.setJustificationType (juce::Justification::topLeft);
        info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
        info.setFont (juce::Font (11.0f));
        addAndMakeVisible (info);

        updateLabels();
        setSize (720, 500);
    }

    int getNumRows() override { return (int) events.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= (int) events.size())
            return;

        const auto& e = events[(size_t) rowNumber];
        g.fillAll (rowIsSelected ? juce::Colour (0xff314356) : juce::Colour (0xff242a30));
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (12.0f));
        g.drawText (describeEvent (e), 6, 0, width - 12, height, juce::Justification::centredLeft, true);
    }

    void selectedRowsChanged (int lastRowSelected) override
    {
        selected = lastRowSelected;
        loadSelectedToForm();
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        selected = row;
        loadSelectedToForm();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        title.setBounds (r.removeFromTop (28));
        r.removeFromTop (6);

        auto listArea = r.removeFromTop (180);
        list.setBounds (listArea);
        r.removeFromTop (10);

        const int labelW = 90;
        const int rowH = 28;
        auto formRow = [&] (juce::Label& label, juce::Component& control)
        {
            auto line = r.removeFromTop (rowH);
            label.setBounds (line.removeFromLeft (labelW));
            control.setBounds (line.removeFromLeft (juce::jmax (160, line.getWidth())));
            r.removeFromTop (4);
        };

        formRow (typeLabel, typeBox);
        formRow (timeLabel, timeEditor);
        formRow (channelLabel, channelEditor);

        {
            auto line = r.removeFromTop (rowH);
            data1Label.setBounds (line.removeFromLeft (labelW));
            data1Editor.setBounds (line.removeFromLeft (juce::jmax (120, line.getWidth() / 2)));
            data2Label.setBounds (line.removeFromLeft (labelW / 2));
            data2Editor.setBounds (line);
            r.removeFromTop (4);
        }

        formRow (extraLabel, extraEditor);

        auto buttons = r.removeFromTop (34);
        addButton.setBounds (buttons.removeFromLeft (110)); buttons.removeFromLeft (6);
        updateButton.setBounds (buttons.removeFromLeft (110)); buttons.removeFromLeft (6);
        deleteButton.setBounds (buttons.removeFromLeft (100)); buttons.removeFromLeft (6);
        clearButton.setBounds (buttons.removeFromLeft (90)); buttons.removeFromLeft (6);
        pianoRollButton.setBounds (buttons.removeFromLeft (110)); buttons.removeFromLeft (6);
        ccCurveButton.setBounds (buttons.removeFromLeft (110)); buttons.removeFromLeft (6);
        closeButton.setBounds (buttons.removeFromLeft (90));
        r.removeFromTop (8);
        info.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff2d353f));
    }

private:
    void addLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.75f));
        label.setFont (juce::Font (12.0f));
        addAndMakeVisible (label);
    }

    static int outputTypeForCommand (int commandType)
    {
        switch (commandType)
        {
            case 1: return 0;   // note on
            case 2: return 1;   // note off
            case 3: return 2;   // CC
            case 4: return 3;   // program
            case 5: return 4;   // pitch
            case 6: return 5;
            case 7: return 6;
            case 8: return 7;
            default: return commandType;
        }
    }

    static juce::String typeName (int type)
    {
        switch (type)
        {
            case 0: return "Note On";
            case 1: return "Note Off";
            case 2: return "Control Change";
            case 3: return "Program Change";
            case 4: return "Pitch Bend";
            case 5: return "Channel Pressure";
            case 6: return "Poly Pressure";
            case 7: return "SysEx";
            case 100: return juce::String::fromUTF8 ("Note + duração");
            case 101: return "Bank + Program";
            case 102: return "NRPN";
            case 103: return "RPN";
            default: return "?";
        }
    }

    static int commandTypeForOutputType (int type)
    {
        switch (type)
        {
            case 0: return 1;
            case 1: return 2;
            case 2: return 3;
            case 3: return 4;
            case 4: return 5;
            case 5: return 6;
            case 6: return 7;
            case 7: return 8;
            default: return 3;
        }
    }

    static juce::String describeEvent (const Project::MidiEvent& e)
    {
        juce::String s;
        s << juce::String (e.timeSec, 4) << "s  "
          << typeName (e.type).paddedRight (' ', 16)
          << " ch" << e.channel;

        switch (e.type)
        {
            case 0:
            case 1:
                s << " note=" << e.data1 << " vel=" << e.data2;
                if (e.type == 0 && e.lengthSec > 0.0) s << " len=" << juce::String (e.lengthSec, 3);
                break;
            case 2: s << " cc=" << e.data1 << " val=" << e.data2; break;
            case 3: s << " prog=" << e.data1; break;
            case 4: s << " val=" << e.data1; break;
            case 5: s << " pressure=" << e.data1; break;
            case 6: s << " note=" << e.data1 << " pressure=" << e.data2; break;
            case 7:
                s << " " << juce::String ((int) e.sysEx.size()) << " inner bytes";
                s << " " << sysExToHex (e.sysEx).substring (0, 48);
                break;
            default: break;
        }
        return s;
    }

    void updateLabels()
    {
        const int command = typeBox.getSelectedId();
        const int type = outputTypeForCommand (command);
        bool showData1 = true, showData2 = true, showExtra = false;
        juce::String data1Text = "Data1", data2Text = "Data2", extraText = juce::String::fromUTF8 ("Extra");

        switch (command)
        {
            case 1: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Velocity"); showExtra = true; extraText = juce::String::fromUTF8 ("Duração (s; opcional)"); break;
            case 2: showData1 = false; showData2 = false; break;   // Note Off uses note + velocity anyway; keep fields visible in output type path
            default: break;
        }

        switch (command)
        {
            case 3: data1Text = juce::String::fromUTF8 ("Controller"); data2Text = juce::String::fromUTF8 ("Valor"); break;
            case 4: data1Text = "Program"; showData2 = false; break;
            case 5: data1Text = juce::String::fromUTF8 ("Pitch 0..16383"); showData2 = false; break;
            case 6: data1Text = juce::String::fromUTF8 ("Pressure"); showData2 = false; break;
            case 7: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Pressure"); break;
            case 8: data1Text = "SysEx"; showData1 = false; showData2 = false; showExtra = true; extraText = "SysEx hex"; break;
            case 100: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Velocity"); showExtra = true; extraText = juce::String::fromUTF8 ("Duração (s)"); break;
            case 101: data1Text = "Program"; data2Text = "Bank 0..16383"; break;
            case 102:
            case 103: data1Text = juce::String::fromUTF8 ("Param 0..16383"); data2Text = juce::String::fromUTF8 ("Valor 0..16383"); break;
            case 2:
                // Note Off output type when loaded/selected; generated command type list starts at 1.
                break;
            default: break;
        }

        // `commandTypeForOutputType(NoteOff)=2`, whereas generated list uses ids 1..8.
        if (command == 2)
        {
            data1Text = juce::String::fromUTF8 ("Note");
            data2Text = juce::String::fromUTF8 ("Velocity");
        }

        // `commandTypeForOutputType` maps generated ids separately; `type` unused in labels.
        (void) type;

        data1Label.setText (data1Text, juce::dontSendNotification);
        data2Label.setText (data2Text, juce::dontSendNotification);
        extraLabel.setText (extraText, juce::dontSendNotification);
        extraLabel.setVisible (showExtra || command == 8 || command == 100);
        extraEditor.setVisible (extraLabel.isVisible());
        data1Editor.setVisible (showData1);
        data2Editor.setVisible (showData2);
        data1Label.setVisible (showData1);
        data2Label.setVisible (showData2);
    }

    void loadSelectedToForm()
    {
        if (selected < 0 || selected >= (int) events.size())
            return;

        const auto& e = events[(size_t) selected];
        typeBox.setSelectedId (commandTypeForOutputType (e.type), juce::dontSendNotification);
        timeEditor.setText (juce::String (e.timeSec, 6), juce::dontSendNotification);
        channelEditor.setText (juce::String (e.channel), juce::dontSendNotification);
        data1Editor.setText (juce::String (e.data1), juce::dontSendNotification);
        data2Editor.setText (juce::String (e.data2), juce::dontSendNotification);

        if (e.type == 7)
            extraEditor.setText (sysExToHex (e.sysEx), juce::dontSendNotification);
        else if (e.type == 0)
            extraEditor.setText (juce::String (e.lengthSec, 4), juce::dontSendNotification);

        updateLabels();
    }

    int intValue (juce::TextEditor& ed, int lo, int hi, int fallback = 0) const
    {
        auto text = ed.getText().replaceCharacter (',', '.');
        if (text.isEmpty()) return fallback;
        const int v = text.getIntValue();
        return juce::jlimit (lo, hi, v);
    }

    double doubleValue (juce::TextEditor& ed, double lo, double hi, double fallback = 0.0) const
    {
        auto text = ed.getText().replaceCharacter (',', '.');
        if (text.isEmpty()) return fallback;
        const double v = text.getDoubleValue();
        if (! std::isfinite (v)) return fallback;
        return juce::jlimit (lo, hi, v);
    }

    Project::MidiEvent baseEventFromForm() const
    {
        Project::MidiEvent ev;
        ev.track = trackIndex;
        ev.timeSec = doubleValue (const_cast<juce::TextEditor&> (timeEditor), 0.0, 1.0e9, 0.0);
        ev.channel = intValue (const_cast<juce::TextEditor&> (channelEditor), 1, 16, midiChannel);
        return ev;
    }

    std::vector<Project::MidiEvent> makeInsertionEvents() const
    {
        std::vector<Project::MidiEvent> out;
        const int command = typeBox.getSelectedId();
        const double timeSec = baseEventFromForm().timeSec;
        const int channel = baseEventFromForm().channel;
        const int data1 = intValue (const_cast<juce::TextEditor&> (data1Editor), 0, 16383, 0);
        const int data2 = intValue (const_cast<juce::TextEditor&> (data2Editor), 0, 16383, 0);

        auto simple = [&] (int type, int d1, int d2, double atSec, int ch = -1) -> Project::MidiEvent
        {
            Project::MidiEvent ev;
            ev.track = trackIndex;
            ev.timeSec = atSec;
            ev.type = type;
            ev.channel = ch > 0 ? ch : channel;
            ev.data1 = juce::jlimit (0, type == 4 ? 16383 : 127, d1);
            ev.data2 = juce::jlimit (0, type == 4 ? 16383 : 127, d2);
            return ev;
        };

        switch (command)
        {
            case 1:   // Note On
            {
                auto ev = simple (0, data1, juce::jlimit (0,127,data2), timeSec);
                ev.lengthSec = 0.0;
                out.push_back (ev); break;
            }
            case 2: out.push_back (simple (1, juce::jlimit(0,127,data1), juce::jlimit(0,127,data2), timeSec)); break;   // Note Off
            case 3: out.push_back (simple (2, juce::jlimit(0,127,data1), juce::jlimit(0,127,data2), timeSec)); break;   // CC
            case 4: out.push_back (simple (3, juce::jlimit(0,127,data1), 0, timeSec)); break;   // Program
            case 5: out.push_back (simple (4, data1, 0, timeSec)); break;   // Pitch Bend
            case 6: out.push_back (simple (5, juce::jlimit(0,127,data1), 0, timeSec)); break;   // Channel Pressure
            case 7: out.push_back (simple (6, juce::jlimit(0,127,data1), juce::jlimit(0,127,data2), timeSec)); break;   // Poly Pressure
            case 8:
            {
                auto ev = simple (7, 0, 0, timeSec);
                ev.sysEx = parseSysExHex (extraEditor.getText());
                out.push_back (ev); break;
            }
            case 100:   // Note + duração
            {
                const int note = juce::jlimit (0, 127, data1);
                const int velocity = juce::jlimit (0, 127, data2);
                const double len = doubleValue (const_cast<juce::TextEditor&> (extraEditor), 0.001, 3600.0, 0.25);
                auto on = simple (0, note, velocity, timeSec);
                on.lengthSec = len;
                auto off = simple (1, note, 0, timeSec + len);
                off.lengthSec = 0.0;
                out.push_back (on); out.push_back (off); break;
            }
            case 101:   // Bank + Program
            {
                const int program = juce::jlimit (0, 127, data1);
                const int bank = juce::jlimit (0, 16383, data2);
                out.push_back (simple (2, 0,  (bank >> 7) & 127, timeSec));   // CC0 bank MSB
                out.push_back (simple (2, 32, bank & 127, timeSec));           // CC32 bank LSB
                out.push_back (simple (3, program, 0, timeSec));               // Program
                break;
            }
            case 102:   // NRPN
            case 103:   // RPN
            {
                const bool nrpn = command == 102;
                const int param = juce::jlimit (0, 16383, data1);
                const int value = juce::jlimit (0, 16383, data2);
                const int paramControllerHi = nrpn ? 99 : 101;
                const int paramControllerLo = nrpn ? 98 : 100;
                out.push_back (simple (2, paramControllerHi, (param >> 7) & 127, timeSec));
                out.push_back (simple (2, paramControllerLo, param & 127, timeSec));
                out.push_back (simple (2, 6,  (value >> 7) & 127, timeSec));   // data entry MSB
                out.push_back (simple (2, 38, value & 127, timeSec));          // data entry LSB
                out.push_back (simple (2, paramControllerHi, 127, timeSec));   // null
                out.push_back (simple (2, paramControllerLo, 127, timeSec));
                break;
            }
            default: break;
        }

        return out;
    }

    void insertFromForm()
    {
        auto additions = makeInsertionEvents();
        if (additions.empty())
            return;

        events.insert (events.end(), additions.begin(), additions.end());
        applyEvents();

        // Limpa para outro comando, preservando tempo/canal.
        const int channel = additions.front().channel;
        const double t = additions.front().timeSec;
        data1Editor.setText ("7", juce::dontSendNotification);
        data2Editor.setText ("127", juce::dontSendNotification);
        extraEditor.setText ("0.25", juce::dontSendNotification);
        channelEditor.setText (juce::String (channel), juce::dontSendNotification);
        timeEditor.setText (juce::String (t, 6), juce::dontSendNotification);
    }

    int findMatchingNoteOffEvent (const Project::MidiEvent& on, int onIndex) const
    {
        int best = -1;
        double bestTime = 1.0e30;

        for (int i = 0; i < (int) events.size(); ++i)
        {
            if (i == onIndex) continue;
            const auto& e = events[(size_t) i];
            if (e.type != 1 || e.track != on.track || e.channel != on.channel || e.data1 != on.data1) continue;
            if (e.timeSec + 1.0e-9 < on.timeSec) continue;
            if (e.timeSec < bestTime)
            {
                best = i;
                bestTime = e.timeSec;
            }
        }
        return best;
    }

    void updateSelected()
    {
        if (selected < 0 || selected >= (int) events.size())
            return;

        const int command = typeBox.getSelectedId();
        // `Atualizar` edita eventos output; comandos generated precisam `Adicionar`.
        if (command >= 100)
            return;

        const Project::MidiEvent original = events[(size_t) selected];
        int originalOffIndex = original.type == 0 ? findMatchingNoteOffEvent (original, selected) : -1;
        const int originalOnIndex = selected;

        Project::MidiEvent ev;
        ev.track = trackIndex;
        ev.timeSec = baseEventFromForm().timeSec;
        ev.channel = baseEventFromForm().channel;
        ev.type = outputTypeForCommand (command);
        ev.data1 = intValue (const_cast<juce::TextEditor&> (data1Editor), 0, ev.type == 4 ? 16383 : 127, 0);
        ev.data2 = intValue (const_cast<juce::TextEditor&> (data2Editor), 0, ev.type == 4 ? 16383 : 127, 0);

        if (ev.type == 0 || ev.type == 1 || ev.type == 2 || ev.type == 3 || ev.type == 4 || ev.type == 5 || ev.type == 6)
        {
            if (ev.type != 4)
            {
                ev.data1 = juce::jlimit (0, 127, ev.data1);
                ev.data2 = juce::jlimit (0, 127, ev.data2);
            }
        }

        if (ev.type == 7)
            ev.sysEx = parseSysExHex (extraEditor.getText());

        double lengthSec = original.lengthSec;
        if (original.type == 0 && originalOffIndex >= 0)
            lengthSec = juce::jmax (0.0, events[(size_t) originalOffIndex].timeSec - original.timeSec);
        if (original.type == 0 && ev.type == 0 && extraEditor.isVisible())
            lengthSec = doubleValue (const_cast<juce::TextEditor&> (extraEditor), 0.0, 3600.0, lengthSec);

        ev.lengthSec = (ev.type == 0) ? juce::jmax (0.0, lengthSec) : 0.0;

        // Ao editar Note On, sincroniza Note Off correspondente:
        // tempo/canal/note/duração; note-off explícito não fica órfão.
        if (originalOffIndex >= 0)
        {
            events.erase (events.begin() + originalOffIndex);
            if (originalOffIndex < originalOnIndex)
            {
                // Não deveria acontecer; protege índices.
                selected = juce::jlimit (0, juce::jmax (0, (int) events.size() - 1), selected - 1);
            }
        }

        // `selected` continua no note-on porque matching note-off vem depois.
        if (selected < 0 || selected >= (int) events.size())
            return;

        events[(size_t) selected] = ev;

        if (original.type == 0 && ev.type == 0 && ev.lengthSec > 0.0)
        {
            Project::MidiEvent off = ev;
            off.type = 1;
            off.timeSec = ev.timeSec + ev.lengthSec;
            off.data2 = 0;
            off.lengthSec = 0.0;
            events.push_back (off);   // `applyEvents()` ordena; `render` usa note-off
        }

        applyEvents();
    }

    void deleteSelected()
    {
        if (selected < 0 || selected >= (int) events.size())
            return;

        events.erase (events.begin() + selected);
        if (selected >= (int) events.size()) selected = (int) events.size() - 1;
        applyEvents();
    }

    void showPianoRoll()
    {
        auto* content = new MidiPianoRollEditor (events, trackIndex, midiChannel,
            [this] (std::vector<Project::MidiEvent> updated)
            {
                events = std::move (updated);
                applyEvents();   // reordena + propaga; `PianoRoll` emite add/move/resize/delete
            });

        juce::DialogWindow::LaunchOptions opts;
        opts.content = juce::OptionalScopedPointer<juce::Component> (content, true);
        opts.dialogTitle = juce::String::fromUTF8 ("Piano roll MIDI");
        opts.dialogBackgroundColour = juce::Colour (0xff232930);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;
        opts.componentToCentreAround = this;
        opts.launchAsync();
    }

    void showCcCurve()
    {
        // Abre curva no controller da caixa `data1`, se já houver CC selecionada; senão CC7 volume.
        int controller = 7;
        if (selected >= 0 && selected < (int) events.size()
            && events[(size_t) selected].type == 2)
            controller = juce::jlimit (0,127,events[(size_t) selected].data1);
        else if (data1Editor.getText().isNotEmpty())
            controller = juce::jlimit (0,127,data1Editor.getText().getIntValue());

        auto* content = new MidiCcCurveEditor (events, trackIndex, midiChannel, controller,
            [this] (std::vector<Project::MidiEvent> updated)
            {
                events = std::move (updated);
                applyEvents();
            });

        juce::DialogWindow::LaunchOptions opts;
        opts.content = juce::OptionalScopedPointer<juce::Component> (content, true);
        opts.dialogTitle = juce::String::fromUTF8 ("Curva MIDI CC");
        opts.dialogBackgroundColour = juce::Colour (0xff232930);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;
        opts.componentToCentreAround = this;
        opts.launchAsync();
    }

    static int typeRank (int type)
    {
        if (type == 1) return 0;   // note-off
        if (type == 0) return 2;   // note-on
        return 1;
    }

    void sortEvents()
    {
        std::stable_sort (events.begin(), events.end(),
                          [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                          {
                              if (std::abs (a.timeSec - b.timeSec) > 1.0e-9) return a.timeSec < b.timeSec;
                              if (typeRank (a.type) != typeRank (b.type)) return typeRank (a.type) < typeRank (b.type);
                              if (a.channel != b.channel) return a.channel < b.channel;
                              return a.data1 < b.data1;
                          });
    }

    void applyEvents()
    {
        sortEvents();
        list.updateContent();
        list.repaint();
        if (onApply) onApply (events);
    }

    static juce::String sysExToHex (const std::vector<juce::uint8>& bytes)
    {
        juce::String s;
        for (auto b : bytes)
        {
            if (s.isNotEmpty()) s += " ";
            s += juce::String::formatted ("%02X", (int) b);
        }
        return s;
    }

    static std::vector<juce::uint8> parseSysExHex (const juce::String& inputIn)
    {
        std::vector<juce::uint8> out;
        juce::StringArray tokens = juce::StringArray::fromTokens (inputIn.replaceCharacter (',', ' ')
                                                                       .replaceCharacter (';', ' '), " \t", "");

        if (tokens.size() == 1)
        {
            // Hex contíguo, com/sem F0/F7.
            juce::String hex = tokens[0].retainCharacters ("0123456789abcdefABCDEF");
            if (hex.startsWithIgnoreCase ("F0")) hex = hex.substring (2);
            if (hex.endsWithIgnoreCase ("F7")) hex = hex.dropLastCharacters (2);
            for (int i = 0; i + 1 < hex.length(); i += 2)
            {
                int v = hex.substring (i, i + 2).getHexValue32();
                v = juce::jlimit (0, 127, v);
                out.push_back ((juce::uint8) v);
            }
            return out;
        }

        bool first = true, last = false;
        for (auto token : tokens)
        {
            token = token.trim();
            if (token.isEmpty()) continue;
            if (token.startsWithIgnoreCase ("0x")) token = token.substring (2);
            int v = token.getHexValue32();
            const bool isF0 = first && v == 0xF0;
            const bool isF7 = v == 0xF7;
            first = false;
            last = isF7;
            if (isF0 || isF7) continue;
            v = juce::jlimit (0, 127, v);
            out.push_back ((juce::uint8) v);
        }
        (void) last;
        return out;
    }

    std::vector<Project::MidiEvent> events;
    int trackIndex = 0;
    int midiChannel = 1;
    int selected = -1;
    std::function<void (std::vector<Project::MidiEvent>)> onApply;

    juce::Label title;
    juce::ListBox list;
    juce::ComboBox typeBox;
    juce::TextEditor timeEditor, channelEditor, data1Editor, data2Editor, extraEditor;
    juce::Label typeLabel, timeLabel, channelLabel, data1Label, data2Label, extraLabel, info;
    juce::TextButton addButton, updateButton, deleteButton, clearButton, pianoRollButton, ccCurveButton, closeButton;
};
