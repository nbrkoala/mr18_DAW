#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_core/juce_core.h>
#include <map>
#include <memory>
#include <vector>

// Roteamento MIDI externo. Não toca audio/metrônomo/CLICK nem mixer.
class MidiRouter
{
public:
    ~MidiRouter()
    {
        panic();
        outputs.clear();
    }

    void refreshOutputs()
    {
        auto fresh = juce::MidiOutput::getAvailableDevices();
        bool topologyChanged = fresh.size() != available.size();

        if (! topologyChanged)
            for (int i = 0; i < fresh.size(); ++i)
                if (fresh[i] != available[i]) { topologyChanged = true; break; }

        // Fecha outputs removidos; reconectados podem ser reabertos sob demanda.
        if (topologyChanged)
        {
            panic();
            for (auto it = outputs.begin(); it != outputs.end();)
            {
                bool stillThere = false;
                for (const auto& d : fresh)
                    if (d.identifier == juce::String::fromUTF8 (it->first.c_str()))
                    {
                        stillThere = true;
                        break;
                    }
                if (! stillThere) it = outputs.erase (it);
                else ++it;
            }
        }

        available = fresh;
    }

    std::vector<juce::MidiDeviceInfo> availableOutputs() const
    {
        return std::vector<juce::MidiDeviceInfo> (available.begin(), available.end());
    }

    void rescan()
    {
        refreshOutputs();
    }

    juce::MidiOutput* ensureOutput (const juce::String& identifier)
    {
        if (identifier.isEmpty())
            return nullptr;

        auto it = outputs.find (identifier.toStdString());

        if (it != outputs.end())
            return it->second.get();

        auto out = juce::MidiOutput::openDevice (identifier);
        if (out == nullptr)
            return nullptr;

        out->startBackgroundThread();
        auto* raw = out.get();
        outputs[identifier.toStdString()] = std::move (out);
        return raw;
    }

    void sendMessageNow (const juce::String& identifier, const juce::MidiMessage& msg)
    {
        if (auto* out = ensureOutput (identifier))
            out->sendMessageNow (msg);
    }

    void sendMidiStart (const juce::String& identifier)   { sendMessageNow (identifier, juce::MidiMessage::midiStart()); }
    void sendMidiStop (const juce::String& identifier)    { sendMessageNow (identifier, juce::MidiMessage::midiStop()); }
    void sendMidiContinue (const juce::String& identifier){ sendMessageNow (identifier, juce::MidiMessage::midiContinue()); }
    void sendSongPosition (const juce::String& identifier, int midiBeats)
    {
        sendMessageNow (identifier, juce::MidiMessage::songPositionPointer (juce::jmax (0, midiBeats)));
    }

    void sendMidiStartAll()    { for (auto& kv : outputs) if (kv.second) kv.second->sendMessageNow (juce::MidiMessage::midiStart()); }
    void sendMidiStopAll()     { for (auto& kv : outputs) if (kv.second) kv.second->sendMessageNow (juce::MidiMessage::midiStop()); }
    void sendMidiContinueAll() { for (auto& kv : outputs) if (kv.second) kv.second->sendMessageNow (juce::MidiMessage::midiContinue()); }
    void sendSongPositionAll (int midiBeats)
    {
        const int pos = juce::jmax (0, midiBeats);
        for (auto& kv : outputs) if (kv.second) kv.second->sendMessageNow (juce::MidiMessage::songPositionPointer (pos));
    }

    void sendBlock (const juce::String& identifier, const juce::MidiBuffer& buffer, double sampleRate)
    {
        if (buffer.isEmpty())
            return;

        if (auto* out = ensureOutput (identifier))
        {
            out->sendBlockOfMessages (buffer,
                                      (double) juce::Time::getMillisecondCounter(),
                                      sampleRate > 0.0 ? sampleRate : 48000.0);
        }
    }

    void sendBlockImmediate (const juce::String& identifier, const juce::MidiBuffer& buffer)
    {
        if (buffer.isEmpty())
            return;

        if (auto* out = ensureOutput (identifier))
            out->sendBlockOfMessagesNow (buffer);
    }

    bool outputOpen (const juce::String& identifier) const
    {
        return outputs.find (identifier.toStdString()) != outputs.end();
    }

    void sendTest (const juce::String& identifier, int channel, double sampleRate = 48000.0)
    {
        if (identifier.isEmpty())
            return;

        const int ch = juce::jlimit (1, 16, channel);
        juce::MidiBuffer buffer;
        const int noteOnPos = 0;
        const int noteOffPos = juce::jmax (1, (int) std::round (sampleRate * 0.12));
        buffer.addEvent (juce::MidiMessage::noteOn (ch, 60, (juce::uint8) 100), noteOnPos);
        buffer.addEvent (juce::MidiMessage::noteOff (ch, 60, (juce::uint8) 0), noteOffPos);
        sendBlock (identifier, buffer, sampleRate);
    }

    void panic()
    {
        // Todos os canais, todas as saídas já abertas. Não abre destino novo.
        for (auto& kv : outputs)
        {
            auto* out = kv.second.get();
            if (out == nullptr)
                continue;

            out->clearAllPendingMessages();

            for (int ch = 1; ch <= 16; ++ch)
            {
                out->sendMessageNow (juce::MidiMessage::allNotesOff (ch));
                out->sendMessageNow (juce::MidiMessage::allSoundOff (ch));
                out->sendMessageNow (juce::MidiMessage::allControllersOff (ch));
                out->sendMessageNow (juce::MidiMessage::pitchWheel (ch, 8192));
                // Sustain off explicitamente, alguns dispositivos não tratam reset total.
                out->sendMessageNow (juce::MidiMessage::controllerEvent (ch, 64, 0));
                out->sendMessageNow (juce::MidiMessage::controllerEvent (ch, 123, 0));
                out->sendMessageNow (juce::MidiMessage::controllerEvent (ch, 120, 0));
            }
        }
    }

    void clearPending()
    {
        for (auto& kv : outputs)
            if (kv.second != nullptr)
                kv.second->clearAllPendingMessages();
    }

private:
    juce::Array<juce::MidiDeviceInfo> available;
    std::map<std::string, std::unique_ptr<juce::MidiOutput>> outputs;
};
