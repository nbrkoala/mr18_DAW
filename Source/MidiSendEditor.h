#pragma once

#include "Session.h"
#include "MidiRouter.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <vector>
#include <functional>

//==============================================================================
// Ponte de MIDI Learn: a UI arma um callback; MainComponent entrega, na
// message thread, cada mensagem que chega dos controladores. Apenas um
// ouvinte por vez (a última janela aberta ganha).
class MidiLearnHub
{
public:
    void listen (std::function<void (const juce::MidiMessage&)> cb) { callback = std::move (cb); }
    void cancel() { callback = nullptr; }
    bool isListening() const { return callback != nullptr; }

    void deliver (const juce::MidiMessage& msg)
    {
        if (callback)
            callback (msg);
    }

private:
    std::function<void (const juce::MidiMessage&)> callback;
};

//==============================================================================
// Editor de mensagens MIDI de envio rápido para uma trilha MIDI.
// Mostra na tela as mensagens configuradas e permite adicionar/editar/enviar/apagar cada uma.
class MidiSendEditor : public juce::Component,
                       private juce::ListBoxModel
{
public:
    MidiSendEditor (MidiRouter& routerIn,
                    const juce::String& outputIdIn,
                    int midiChannelIn,
                    std::vector<Project::MidiEvent> messagesIn,
                    std::function<void (const std::vector<Project::MidiEvent>&)> onApplyIn,
                    double defaultTimeSecIn = 0.0,
                    MidiLearnHub* learnHubIn = nullptr)
        : router (routerIn), outputId (outputIdIn), midiChannel (juce::jlimit (1, 16, midiChannelIn)),
          messages (std::move (messagesIn)), onApply (std::move (onApplyIn)),
          defaultTimeSec (defaultTimeSecIn), learnHub (learnHubIn)
    {
        setSize (700, 420);

        title.setText (juce::String::fromUTF8 ("Mensagens MIDI de envio"), juce::dontSendNotification);
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        addAndMakeVisible (title);

        list.setModel (this);
        list.setRowHeight (26);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff242a30));
        addAndMakeVisible (list);

        // Formulário de edição
        typeBox.addItem ("Note On", 1);
        typeBox.addItem ("Note Off", 2);
        typeBox.addItem ("Control Change", 3);
        typeBox.addItem ("Program Change", 4);
        typeBox.addItem ("Pitch Bend", 5);
        typeBox.addItem ("Channel Pressure", 6);
        typeBox.addItem ("Poly Pressure", 7);
        typeBox.addItem ("SysEx", 8);
        typeBox.setSelectedId (3, juce::dontSendNotification);
        typeBox.onChange = [this] { updateLabels(); };
        addAndMakeVisible (typeBox);

        channelEditor.setText (juce::String (midiChannel), juce::dontSendNotification);
        channelEditor.setInputRestrictions (0, "0123456789,-; ");
        channelEditor.setTooltip (juce::String::fromUTF8 ("Canal ou máscara: 1, 3, 5 ou 1-4"));
        addAndMakeVisible (channelEditor);

        data1Editor.setText ("7", juce::dontSendNotification);
        data1Editor.setInputRestrictions (0, "0123456789.,");
        addAndMakeVisible (data1Editor);

        data2Editor.setText ("127", juce::dontSendNotification);
        data2Editor.setInputRestrictions (0, "0123456789.,");
        addAndMakeVisible (data2Editor);

        extraEditor.setText ("0", juce::dontSendNotification);
        extraEditor.setInputRestrictions (0, "0123456789.,");
        addAndMakeVisible (extraEditor);

        timeEditor.setText (juce::String (defaultTimeSec, 6), juce::dontSendNotification);
        timeEditor.setInputRestrictions (0, "0123456789.,");
        timeEditor.setTooltip (juce::String::fromUTF8 ("Posição na timeline (s)"));
        addAndMakeVisible (timeEditor);

        addLabel (typeLabel, juce::String::fromUTF8 ("Tipo"));
        addLabel (timeLabel, juce::String::fromUTF8 ("Tempo (s)"));
        addLabel (channelLabel, juce::String::fromUTF8 ("Canal"));
        addLabel (data1Label, "Data 1");
        addLabel (data2Label, "Data 2");
        addLabel (extraLabel, juce::String::fromUTF8 ("Extra"));

        sendButton.setButtonText (juce::String::fromUTF8 ("Enviar agora"));
        sendButton.onClick = [this] { sendSelected(); };
        addButton.setButtonText (juce::String::fromUTF8 ("Adicionar"));
        addButton.onClick = [this] { addFromForm(); };
        updateButton.setButtonText (juce::String::fromUTF8 ("Atualizar"));
        updateButton.onClick = [this] { updateSelected(); };
        deleteButton.setButtonText (juce::String::fromUTF8 ("Apagar"));
        deleteButton.onClick = [this] { deleteSelected(); };
        clearButton.setButtonText (juce::String::fromUTF8 ("Limpar tudo"));
        clearButton.onClick = [this] { clearAll(); };
        learnButton.setButtonText (juce::String::fromUTF8 ("Aprender"));
        learnButton.setTooltip (juce::String::fromUTF8 ("Armar: a próxima mensagem do controlador preenche o formulário"));
        learnButton.onClick = [this] { armLearn(); };
        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (onClose) onClose();
        };

        addAndMakeVisible (sendButton);
        addAndMakeVisible (addButton);
        addAndMakeVisible (updateButton);
        addAndMakeVisible (deleteButton);
        addAndMakeVisible (clearButton);
        addAndMakeVisible (learnButton);
        addAndMakeVisible (closeButton);

        info.setJustificationType (juce::Justification::topLeft);
        info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
        info.setFont (juce::Font (11.0f));
        addAndMakeVisible (info);

        updateLabels();

        // Se abriu na posição do playhead, seleciona a mensagem mais próxima (≤0,1 s).
        if (defaultTimeSec > 0.0 && ! messages.empty())
        {
            int best = -1;
            double bestDelta = 0.1;
            for (int i = 0; i < (int) messages.size(); ++i)
            {
                const double delta = std::abs (messages[(size_t) i].timeSec - defaultTimeSec);
                if (delta <= bestDelta) { bestDelta = delta; best = i; }
            }
            if (best >= 0)
            {
                selected = best;
                list.selectRow (best);
                loadSelectedToForm();
            }
        }
    }

    ~MidiSendEditor() override
    {
        if (learnActive && learnHub != nullptr)
            learnHub->cancel();   // não deixa callback apontando p/ editor destruído
    }

    int getNumRows() override { return (int) messages.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= (int) messages.size())
            return;

        const auto& e = messages[(size_t) rowNumber];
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

        auto listArea = r.removeFromTop (160);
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
        sendButton.setBounds (buttons.removeFromLeft (100)); buttons.removeFromLeft (5);
        addButton.setBounds (buttons.removeFromLeft (85)); buttons.removeFromLeft (5);
        updateButton.setBounds (buttons.removeFromLeft (85)); buttons.removeFromLeft (5);
        deleteButton.setBounds (buttons.removeFromLeft (75)); buttons.removeFromLeft (5);
        clearButton.setBounds (buttons.removeFromLeft (90)); buttons.removeFromLeft (5);
        learnButton.setBounds (buttons.removeFromLeft (85)); buttons.removeFromLeft (5);
        closeButton.setBounds (buttons.removeFromLeft (80));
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

    static juce::String describeEvent (const Project::MidiEvent& e)
    {
        juce::String s;
        s << "[" << juce::String (e.timeSec, 3) << "s] "
          << typeName (e.type).paddedRight (' ', 14)
          << " ch" << (e.channelMask != 0 ? channelMaskText (e.channelMask) : juce::String (e.channel));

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
                s << " SysEx " << juce::String ((int) e.sysEx.size()) << " bytes";
                break;
            default: break;
        }
        return s;
    }

    // ---- máscara de canais (ex.: "1,3,5" ou "1-4") ----
    static juce::String channelMaskText (int mask)
    {
        juce::StringArray parts;

        for (int c = 1; c <= 16; ++c)
            if ((mask & (1 << (c - 1))) != 0)
                parts.add (juce::String (c));

        return parts.joinIntoString (",");
    }

    static int parseChannelMask (const juce::String& text)
    {
        int mask = 0;
        juce::StringArray tokens = juce::StringArray::fromTokens (text, ",; ", "");

        for (auto t : tokens)
        {
            t = t.trim();
            if (t.isEmpty()) continue;

            if (t.containsChar ('-'))
            {
                int a = t.upToFirstOccurrenceOf ("-", false, false).trim().getIntValue();
                int b = t.fromFirstOccurrenceOf ("-", false, false).trim().getIntValue();
                a = juce::jlimit (1, 16, a == 0 ? 1 : a);
                b = juce::jlimit (1, 16, b == 0 ? 16 : b);
                if (a > b) std::swap (a, b);

                for (int c = a; c <= b; ++c)
                    mask |= 1 << (c - 1);
            }
            else
            {
                const int c = juce::jlimit (1, 16, t.getIntValue());

                if (c > 0)
                    mask |= 1 << (c - 1);
            }
        }

        return mask;
    }

    static int firstChannel (int mask)
    {
        for (int c = 1; c <= 16; ++c)
            if ((mask & (1 << (c - 1))) != 0)
                return c;

        return 1;
    }

    static std::vector<int> channelsFor (int mask)
    {
        std::vector<int> out;

        for (int c = 1; c <= 16; ++c)
            if ((mask & (1 << (c - 1))) != 0)
                out.push_back (c);

        return out;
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
            default: return "?";
        }
    }

    void updateLabels()
    {
        const int command = typeBox.getSelectedId();
        bool showData1 = true, showData2 = true, showExtra = false;
        juce::String data1Text = "Data 1", data2Text = "Data 2", extraText = juce::String::fromUTF8 ("Extra");

        switch (command)
        {
            case 1: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Velocity"); showExtra = true; extraText = juce::String::fromUTF8 ("Duração (s)"); break;
            case 2: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Velocity"); break;
            case 3: data1Text = juce::String::fromUTF8 ("Controller"); data2Text = juce::String::fromUTF8 ("Valor"); break;
            case 4: data1Text = "Program"; showData2 = false; break;
            case 5: data1Text = juce::String::fromUTF8 ("Pitch 0..16383"); showData2 = false; break;
            case 6: data1Text = juce::String::fromUTF8 ("Pressure"); showData2 = false; break;
            case 7: data1Text = juce::String::fromUTF8 ("Note"); data2Text = juce::String::fromUTF8 ("Pressure"); break;
            case 8: data1Text = "SysEx"; showData1 = false; showData2 = false; showExtra = true; extraText = "SysEx hex"; break;
            default: break;
        }

        data1Label.setText (data1Text, juce::dontSendNotification);
        data2Label.setText (data2Text, juce::dontSendNotification);
        extraLabel.setText (extraText, juce::dontSendNotification);
        extraLabel.setVisible (showExtra);
        extraEditor.setVisible (showExtra);
        data1Editor.setVisible (showData1);
        data2Editor.setVisible (showData2);
        data1Label.setVisible (showData1);
        data2Label.setVisible (showData2);
    }

    void loadSelectedToForm()
    {
        if (selected < 0 || selected >= (int) messages.size())
            return;

        const auto& e = messages[(size_t) selected];
        // Mapeia type interno (0..7) para IDs da combo (1..8)
        int commandId = e.type + 1;
        if (commandId < 1 || commandId > 8) commandId = 3;
        typeBox.setSelectedId (commandId, juce::dontSendNotification);
        timeEditor.setText (juce::String (e.timeSec, 6), juce::dontSendNotification);
        channelEditor.setText (e.channelMask != 0 ? channelMaskText (e.channelMask)
                                                  : juce::String (e.channel),
                               juce::dontSendNotification);
        data1Editor.setText (juce::String (e.data1), juce::dontSendNotification);
        data2Editor.setText (juce::String (e.data2), juce::dontSendNotification);

        if (e.type == 7)
            extraEditor.setText (sysExToHex (e.sysEx), juce::dontSendNotification);
        else if (e.type == 0)
            extraEditor.setText (juce::String (e.lengthSec, 4), juce::dontSendNotification);
        else
            extraEditor.setText ("0", juce::dontSendNotification);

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
        ev.timeSec = doubleValue (const_cast<juce::TextEditor&> (timeEditor), 0.0, 1.0e9, defaultTimeSec);
        ev.channelMask = parseChannelMask (const_cast<juce::TextEditor&> (channelEditor).getText());
        ev.channel = ev.channelMask != 0
                         ? firstChannel (ev.channelMask)
                         : intValue (const_cast<juce::TextEditor&> (channelEditor), 1, 16, midiChannel);
        return ev;
    }

    void addFromForm()
    {
        const int command = typeBox.getSelectedId();
        const int type = command - 1;   // combo 1..8 -> type 0..7
        const auto base = baseEventFromForm();
        const int channel = base.channel;
        const int data1 = intValue (const_cast<juce::TextEditor&> (data1Editor), 0, 16383, 0);
        const int data2 = intValue (const_cast<juce::TextEditor&> (data2Editor), 0, 16383, 0);

        Project::MidiEvent ev;
        ev.track = 0;
        ev.timeSec = base.timeSec;
        ev.type = type;
        ev.channel = channel;
        ev.channelMask = base.channelMask;
        ev.data1 = juce::jlimit (0, type == 4 ? 16383 : 127, data1);
        ev.data2 = juce::jlimit (0, type == 4 ? 16383 : 127, data2);
        ev.lengthSec = 0.0;

        if (type == 7)
            ev.sysEx = parseSysExHex (extraEditor.getText());
        else if (type == 0)
            ev.lengthSec = doubleValue (const_cast<juce::TextEditor&> (extraEditor), 0.0, 3600.0, 0.0);

        messages.push_back (ev);
        applyChanges();
        info.setText (juce::String::fromUTF8 ("Mensagem adicionada."), juce::dontSendNotification);
    }

    void updateSelected()
    {
        if (selected < 0 || selected >= (int) messages.size())
            return;

        const int command = typeBox.getSelectedId();
        const int type = command - 1;
        Project::MidiEvent ev;
        ev.track = 0;
        ev.timeSec = baseEventFromForm().timeSec;
        ev.channel = baseEventFromForm().channel;
        ev.channelMask = baseEventFromForm().channelMask;
        ev.type = type;
        ev.data1 = intValue (const_cast<juce::TextEditor&> (data1Editor), 0, type == 4 ? 16383 : 127, 0);
        ev.data2 = intValue (const_cast<juce::TextEditor&> (data2Editor), 0, type == 4 ? 16383 : 127, 0);
        ev.lengthSec = 0.0;

        if (type == 7)
            ev.sysEx = parseSysExHex (extraEditor.getText());
        else if (type == 0)
            ev.lengthSec = doubleValue (const_cast<juce::TextEditor&> (extraEditor), 0.0, 3600.0, 0.0);

        messages[(size_t) selected] = ev;
        applyChanges();
        info.setText (juce::String::fromUTF8 ("Mensagem atualizada."), juce::dontSendNotification);
    }

    void deleteSelected()
    {
        if (selected < 0 || selected >= (int) messages.size())
            return;

        messages.erase (messages.begin() + selected);
        if (selected >= (int) messages.size()) selected = (int) messages.size() - 1;
        applyChanges();
        info.setText (juce::String::fromUTF8 ("Mensagem apagada."), juce::dontSendNotification);
    }

    void clearAll()
    {
        messages.clear();
        selected = -1;
        applyChanges();
        info.setText (juce::String::fromUTF8 ("Todas as mensagens removidas."), juce::dontSendNotification);
    }

    void sendSelected()
    {
        if (selected < 0 || selected >= (int) messages.size())
        {
            info.setText (juce::String::fromUTF8 ("Selecione uma mensagem na lista."), juce::dontSendNotification);
            return;
        }

        const auto& e = messages[(size_t) selected];

        // Converte Project::MidiEvent para juce::MidiMessage e envia via MidiRouter
        juce::MidiMessage msg;
        bool ok = false;

        switch (e.type)
        {
            case 0:   // Note On
                msg = juce::MidiMessage::noteOn (e.channel, e.data1, (juce::uint8) e.data2);
                ok = true; break;
            case 1:   // Note Off
                msg = juce::MidiMessage::noteOff (e.channel, e.data1, (juce::uint8) e.data2);
                ok = true; break;
            case 2:   // CC
                msg = juce::MidiMessage::controllerEvent (e.channel, e.data1, (juce::uint8) e.data2);
                ok = true; break;
            case 3:   // Program Change
                msg = juce::MidiMessage::programChange (e.channel, e.data1);
                ok = true; break;
            case 4:   // Pitch Bend
                msg = juce::MidiMessage::pitchWheel (e.channel, e.data1);
                ok = true; break;
            case 5:   // Channel Pressure
                msg = juce::MidiMessage::channelPressureChange (e.channel, (juce::uint8) e.data1);
                ok = true; break;
            case 6:   // Poly Pressure
                msg = juce::MidiMessage::aftertouchChange (e.channel, e.data1, (juce::uint8) e.data2);
                ok = true; break;
            case 7:   // SysEx
            {
                juce::MemoryBlock block;
                for (auto b : e.sysEx)
                    block.append (&b, 1);
                msg = juce::MidiMessage::createSysExMessage (block.getData(), (int) block.getSize());
                ok = true; break;
            }
            default: break;
        }

        if (ok)
        {
            // Máscara: envia a mesma mensagem em cada canal marcado.
            const auto channels = e.channelMask != 0 ? channelsFor (e.channelMask)
                                                     : std::vector<int> { e.channel };

            for (int ch : channels)
            {
                juce::MidiMessage out = msg;

                if (out.getChannel() > 0)
                    out.setChannel (ch);

                router.sendMessageNow (outputId, out);
            }

            info.setText (juce::String::fromUTF8 ("Enviado: ") + describeEvent (e), juce::dontSendNotification);
        }
        else
        {
            info.setText (juce::String::fromUTF8 ("Não foi possível enviar."), juce::dontSendNotification);
        }
    }

    // MIDI Learn: arma e preenche o formulário com a próxima mensagem recebida.
    void armLearn()
    {
        if (learnHub == nullptr)
        {
            info.setText (juce::String::fromUTF8 ("MIDI Learn indisponível nesta janela."),
                          juce::dontSendNotification);
            return;
        }

        learnActive = true;
        learnButton.setButtonText (juce::String::fromUTF8 ("Ouvindo..."));
        info.setText (juce::String::fromUTF8 ("Aprender: toque/mova um controle no controlador MIDI..."),
                      juce::dontSendNotification);

        juce::Component::SafePointer<MidiSendEditor> safe (this);
        learnHub->listen ([safe] (const juce::MidiMessage& msg)
        {
            if (safe != nullptr)
                safe->applyLearned (msg);
        });
    }

    void applyLearned (const juce::MidiMessage& msg)
    {
        int command = 0;
        int data1 = 0, data2 = 0;
        juce::String extra;

        if (msg.isNoteOn())              { command = 1; data1 = msg.getNoteNumber(); data2 = msg.getVelocity(); }
        else if (msg.isNoteOff())         { command = 2; data1 = msg.getNoteNumber(); data2 = msg.getVelocity(); }
        else if (msg.isController())      { command = 3; data1 = msg.getControllerNumber(); data2 = msg.getControllerValue(); }
        else if (msg.isProgramChange())   { command = 4; data1 = msg.getProgramChangeNumber(); }
        else if (msg.isPitchWheel())      { command = 5; data1 = msg.getPitchWheelValue(); }
        else if (msg.isChannelPressure()) { command = 6; data1 = msg.getChannelPressureValue(); }
        else if (msg.isAftertouch())      { command = 7; data1 = msg.getNoteNumber(); data2 = msg.getAfterTouchValue(); }
        else if (msg.isSysEx())
        {
            command = 8;
            const std::vector<juce::uint8> raw (msg.getSysExData(),
                                               msg.getSysExData() + msg.getSysExDataSize());
            extra = sysExToHex (raw);
        }
        else
        {
            // Clock/active sensing etc.: ignora e CONTINUA ouvindo.
            return;
        }

        if (learnHub != nullptr)
            learnHub->cancel();

        learnActive = false;
        learnButton.setButtonText (juce::String::fromUTF8 ("Aprender"));

        const int learnedChannel = juce::jlimit (1, 16, msg.getChannel());

        typeBox.setSelectedId (command, juce::dontSendNotification);
        channelEditor.setText (juce::String (learnedChannel), juce::dontSendNotification);
        data1Editor.setText (juce::String (data1), juce::dontSendNotification);
        data2Editor.setText (juce::String (data2), juce::dontSendNotification);

        if (extra.isNotEmpty())
            extraEditor.setText (extra, juce::dontSendNotification);

        updateLabels();
        info.setText (juce::String::fromUTF8 ("Aprendido: ") + typeName (command - 1)
                          + " ch" + juce::String (learnedChannel),
                      juce::dontSendNotification);
    }

    void applyChanges()
    {
        list.updateContent();
        list.repaint();
        if (onApply) onApply (messages);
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

        bool first = true;
        for (auto token : tokens)
        {
            token = token.trim();
            if (token.isEmpty()) continue;
            if (token.startsWithIgnoreCase ("0x")) token = token.substring (2);
            int v = token.getHexValue32();
            const bool isF0 = first && v == 0xF0;
            const bool isF7 = v == 0xF7;
            first = false;
            if (isF0 || isF7) continue;
            v = juce::jlimit (0, 127, v);
            out.push_back ((juce::uint8) v);
        }
        return out;
    }

    MidiRouter& router;
    juce::String outputId;
    int midiChannel;
    std::vector<Project::MidiEvent> messages;   // cópia: escritas voltam via onApply
    std::function<void (const std::vector<Project::MidiEvent>&)> onApply;
    double defaultTimeSec = 0.0;
    MidiLearnHub* learnHub = nullptr;   // opcional: recebe mensagens do controlador
    bool learnActive = false;

    int selected = -1;

public:
    std::function<void()> onClose;

private:
    juce::Label title;
    juce::ListBox list;
    juce::ComboBox typeBox;
    juce::TextEditor timeEditor, channelEditor, data1Editor, data2Editor, extraEditor;
    juce::Label typeLabel, timeLabel, channelLabel, data1Label, data2Label, extraLabel, info;
    juce::TextButton sendButton, addButton, updateButton, deleteButton, clearButton, learnButton, closeButton;
};

//==============================================================================
// Janela flutuante que hospeda o MidiSendEditor.
// Recebe uma CÓPIA das mensagens e devolve as alterações por callback: se a
// faixa for apagada com a janela aberta, nada fica pendurado.
class MidiSendEditorWindow : public juce::DialogWindow
{
public:
    MidiSendEditorWindow (MidiRouter& router,
                          const juce::String& outputId,
                          int midiChannel,
                          std::vector<Project::MidiEvent> messages,
                          std::function<void (const std::vector<Project::MidiEvent>&)> onApply,
                          juce::Component* owner,
                          double defaultTimeSec = 0.0,
                          MidiLearnHub* learnHub = nullptr)
        : juce::DialogWindow (juce::String::fromUTF8 ("Mensagens MIDI de envio"),
                              juce::Colour (0xff232930),
                              true)   // escapeKeyTriggersCloseButton
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        setResizeLimits (600, 400, 1200, 800);

        auto* content = new MidiSendEditor (router, outputId, midiChannel,
                                            std::move (messages), std::move (onApply),
                                            defaultTimeSec, learnHub);
        content->onClose = [this] { delete this; };
        setContentOwned (content, true);

        centreAroundComponent (owner, 600, 420);
        setVisible (true);
    }

    ~MidiSendEditorWindow() override {}

    void closeButtonPressed() override { delete this; }
};