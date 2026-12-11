#pragma once

#include "Project.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

// Renderização pura de eventos MIDI de projeto para `MidiBuffer`, por faixa.
// Não toca em `MidiOutput`, audio, tempo, CLICK, clipes ou projeto.
namespace MidiRender
{
    struct Event
    {
        int samplePos = 0;
        juce::MidiMessage message;
        int track = -1;
    };

    inline int clampDataByte (int v)
    {
        return juce::jlimit (0, 127, v);
    }

    inline int outputChannelFor (const Project::MidiEvent& e, int trackChannel)
    {
        const int eventChannel = juce::jlimit (1, 16, e.channel > 0 ? e.channel : trackChannel);
        return eventChannel;
    }

    inline juce::MidiMessage messageFor (const Project::MidiEvent& e, int outputChannel, bool remapEventChannel = false)
    {
        const int channel = remapEventChannel
            ? juce::jlimit (1, 16, outputChannel)
            : outputChannelFor (e, outputChannel);

        switch (e.type)
        {
            case 0:
                return juce::MidiMessage::noteOn (channel,
                                                  clampDataByte (e.data1),
                                                  (juce::uint8) clampDataByte (e.data2));
            case 1:
                return juce::MidiMessage::noteOff (channel,
                                                   clampDataByte (e.data1),
                                                   (juce::uint8) clampDataByte (e.data2));
            case 2:
                return juce::MidiMessage::controllerEvent (channel,
                                                           clampDataByte (e.data1),
                                                           clampDataByte (e.data2));
            case 3:
                return juce::MidiMessage::programChange (channel,
                                                         clampDataByte (e.data1));
            case 4:
                return juce::MidiMessage::pitchWheel (channel,
                                                      juce::jlimit (0, 16383, e.data1));
            case 5:
                return juce::MidiMessage::channelPressureChange (channel,
                                                                 clampDataByte (e.data1));
            case 6:
                return juce::MidiMessage::aftertouchChange (channel,
                                                            clampDataByte (e.data1),
                                                            clampDataByte (e.data2));
            case 7:
                if (e.sysEx.empty())
                    return juce::MidiMessage();
                return juce::MidiMessage::createSysExMessage (e.sysEx.data(), (int) e.sysEx.size());
            default:
                return juce::MidiMessage();
        }
    }

    inline bool eventOrderingBefore (const Event& a, const Event& b)
    {
        if (a.samplePos != b.samplePos)
            return a.samplePos < b.samplePos;

        // Note-off antes de note-on no mesmo tempo; CC/program podem vir
        // entre note-off/note-on conforme ordem original, mas nunca atrasar note-off.
        auto typeRank = [] (const juce::MidiMessage& m)
        {
            if (m.isNoteOff()) return 0;
            if (m.isNoteOn()) return 2;
            return 1;
        };

        const int ar = typeRank (a.message);
        const int br = typeRank (b.message);
        if (ar != br) return ar < br;
        return a.track < b.track;
    }

    inline bool trackAudible (const Project::Data& d, int trackIndex)
    {
        if (trackIndex < 0 || trackIndex >= (int) d.tracks.size())
            return false;

        const auto& tr = d.tracks[(size_t) trackIndex];
        if (tr.muted || tr.isFolder || ! tr.isMidi)
            return false;

        bool anyMidiSolo = false;
        for (const auto& t : d.tracks)
            if (t.isMidi && t.solo)
            {
                anyMidiSolo = true;
                break;
            }

        if (anyMidiSolo && ! tr.solo)
            return false;

        return true;
    }

    inline std::vector<Event> renderMidiRangeForTrack (const Project::Data& d,
                                                       int trackIndex,
                                                       double startSec,
                                                       double endSec,
                                                       double sampleRate,
                                                       int numSamples,
                                                       bool remapEventChannel = false)
    {
        std::vector<Event> out;

        if (numSamples <= 0 || sampleRate <= 0.0 || endSec <= startSec)
            return out;

        if (! trackAudible (d, trackIndex))
            return out;

        const int outputChannel = trackIndex < (int) d.tracks.size()
            ? juce::jlimit (1, 16, d.tracks[(size_t) trackIndex].midiChannel)
            : 1;

        for (const auto& src : d.midiEvents)
        {
            if (src.track != trackIndex)
                continue;

            const double t = src.timeSec;
            if (! std::isfinite (t))
                continue;

            if (t < startSec || t >= endSec)
                continue;

            const int samplePos = (int) std::llround ((t - startSec) * sampleRate);

            // Eventos na borda final são excluídos acima; não "colar" na
            // última amostra por arredondamento.
            if (samplePos < 0 || samplePos >= numSamples)
                continue;

            auto msg = messageFor (src, outputChannel, remapEventChannel);
            if (msg.getRawDataSize() <= 0)
                continue;

            out.push_back ({ samplePos, msg, trackIndex });
        }

        // Compatibilidade: note-on com `lengthSec`, sem note-off explícito,
        // sintetiza note-off na duração quando cai dentro da janela.
        std::vector<Event> syntheticOffs;
        for (const auto& src : d.midiEvents)
        {
            if (src.track != trackIndex || src.type != 0 || ! (src.lengthSec > 0.0)) continue;
            if (! std::isfinite (src.timeSec) || ! std::isfinite (src.lengthSec)) continue;

            const int note = clampDataByte (src.data1);
            const int channel = juce::jlimit (1, 16, src.channel > 0 ? src.channel : 1);
            const double offTime = src.timeSec + src.lengthSec;

            bool hasExplicitOff = false;
            for (const auto& other : d.midiEvents)
                if (other.track == src.track && other.type == 1
                    && clampDataByte (other.data1) == note
                    && juce::jlimit (1, 16, other.channel > 0 ? other.channel : 1) == channel
                    && other.timeSec + 1.0e-9 >= src.timeSec)
                {
                    hasExplicitOff = true;
                    break;
                }

            if (hasExplicitOff) continue;
            if (offTime < startSec || offTime >= endSec) continue;

            const int samplePos = (int) std::llround ((offTime - startSec) * sampleRate);
            if (samplePos < 0 || samplePos >= numSamples) continue;

            auto msg = juce::MidiMessage::noteOff (remapEventChannel ? juce::jlimit (1, 16, outputChannel) : channel,
                                                   note, (juce::uint8) 0);
            syntheticOffs.push_back ({ samplePos, msg, trackIndex });
        }

        out.insert (out.end(), syntheticOffs.begin(), syntheticOffs.end());
        std::stable_sort (out.begin(), out.end(), eventOrderingBefore);
        return out;
    }

    inline double quarterBeatsAt (const Project::Data& d, double sec)
    {
        sec = juce::jmax (0.0, sec);
        if (sec <= 0.0) return 0.0;

        auto pts = d.tempoMap;
        std::stable_sort (pts.begin(), pts.end(),
                          [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });

        if (pts.empty())
        {
            const double bpm = juce::jmax (1.0, d.bpm);
            return sec * bpm / 60.0;
        }

        if (pts.front().timeSec > 0.0)
        {
            Project::TempoPoint first;
            first.timeSec = 0.0;
            first.bpm = pts.front().bpm;
            first.numerator = pts.front().numerator;
            first.denominator = pts.front().denominator;
            pts.insert (pts.begin(), first);
        }

        pts.front().timeSec = 0.0;

        double beats = 0.0;
        double t = 0.0;
        double bpm = juce::jmax (1.0, pts.front().bpm);

        for (const auto& p : pts)
        {
            const double nodeTime = juce::jmax (0.0, p.timeSec);
            if (nodeTime > sec) break;
            const double dt = juce::jmax (0.0, juce::jmin (nodeTime, sec) - t);
            beats += dt * bpm / 60.0;
            t = juce::jmin (nodeTime, sec);
            bpm = juce::jmax (1.0, p.bpm);
        }

        if (t < sec)
            beats += (sec - t) * bpm / 60.0;

        return beats;
    }

    inline double timeForQuarterBeat (const Project::Data& d, double targetBeats)
    {
        targetBeats = juce::jmax (0.0, targetBeats);
        if (targetBeats <= 0.0) return 0.0;

        auto pts = d.tempoMap;
        std::stable_sort (pts.begin(), pts.end(),
                          [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });

        if (pts.empty())
        {
            const double bpm = juce::jmax (1.0, d.bpm);
            return targetBeats * 60.0 / bpm;
        }

        if (pts.front().timeSec > 0.0)
        {
            Project::TempoPoint first;
            first.timeSec = 0.0;
            first.bpm = pts.front().bpm;
            first.numerator = pts.front().numerator;
            first.denominator = pts.front().denominator;
            pts.insert (pts.begin(), first);
        }

        pts.front().timeSec = 0.0;

        struct Seg { double t; double beats; double bpm; };
        std::vector<Seg> segs;
        double beats = 0.0;

        for (size_t i = 0; i < pts.size(); ++i)
        {
            const double segStart = juce::jmax (0.0, pts[i].timeSec);
            if (i > 0)
                beats += (segStart - juce::jmax (0.0, pts[i - 1].timeSec)) * juce::jmax (1.0, pts[i - 1].bpm) / 60.0;
            // Recompute robustly below.
            segs.push_back ({ segStart, 0.0, juce::jmax (1.0, pts[i].bpm) });
        }

        // Accumulate from scratch, avoiding duplicated node edge cases.
        segs.clear();
        beats = 0.0;
        double lastT = 0.0;
        double lastBpm = juce::jmax (1.0, pts.front().bpm);
        segs.push_back ({ 0.0, 0.0, lastBpm });

        for (size_t i = 1; i < pts.size(); ++i)
        {
            const double nodeTime = juce::jmax (0.0, pts[i].timeSec);
            if (nodeTime <= lastT) continue;
            beats += (nodeTime - lastT) * lastBpm / 60.0;
            lastT = nodeTime;
            lastBpm = juce::jmax (1.0, pts[i].bpm);
            segs.push_back ({ lastT, beats, lastBpm });
        }

        for (size_t i = 0; i < segs.size(); ++i)
        {
            const double nextBeats = (i + 1 < segs.size()) ? segs[i + 1].beats : 1.0e30;
            if (targetBeats + 1.0e-12 < nextBeats)
                return segs[i].t + (targetBeats - segs[i].beats) * 60.0 / juce::jmax (1.0, segs[i].bpm);
        }

        return lastT + (targetBeats - beats) * 60.0 / lastBpm;
    }

    inline std::vector<Event> renderMidiClockRange (const Project::Data& d,
                                                    double startSec,
                                                    double endSec,
                                                    double sampleRate,
                                                    int numSamples)
    {
        std::vector<Event> out;
        if (numSamples <= 0 || sampleRate <= 0.0 || endSec <= startSec) return out;

        constexpr int pulsesPerQuarter = 24;
        const double totalQuarterBeats = quarterBeatsAt (d, endSec);
        const int totalPulses = (int) std::ceil (totalQuarterBeats * pulsesPerQuarter - 1.0e-9);

        for (int pulse = 0; pulse <= totalPulses; ++pulse)
        {
            const double pulseTime = timeForQuarterBeat (d, (double) pulse / (double) pulsesPerQuarter);
            if (pulseTime < startSec || pulseTime >= endSec) continue;

            const int samplePos = (int) std::llround ((pulseTime - startSec) * sampleRate);
            if (samplePos < 0 || samplePos >= numSamples) continue;

            out.push_back ({ samplePos, juce::MidiMessage::midiClock(), -1 });
        }

        std::stable_sort (out.begin(), out.end(), eventOrderingBefore);
        return out;
    }

    inline std::vector<Event> renderMidiRange (const Project::Data& d,
                                               double startSec,
                                               double endSec,
                                               double sampleRate,
                                               int numSamples,
                                               bool remapEventChannel = false)
    {
        std::vector<Event> out;

        for (size_t track = 0; track < d.tracks.size(); ++track)
        {
            auto evs = renderMidiRangeForTrack (d, (int) track, startSec, endSec, sampleRate, numSamples, remapEventChannel);
            out.insert (out.end(), evs.begin(), evs.end());
        }

        std::stable_sort (out.begin(), out.end(), eventOrderingBefore);
        return out;
    }

    inline void fillMidiBuffer (juce::MidiBuffer& midi,
                                const Project::Data& d,
                                int trackIndex,
                                double startSec,
                                double endSec,
                                double sampleRate,
                                int numSamples,
                                bool remapEventChannel = false)
    {
        auto events = renderMidiRangeForTrack (d, trackIndex, startSec, endSec, sampleRate, numSamples, remapEventChannel);
        for (const auto& e : events)
            midi.addEvent (e.message, e.samplePos);
    }
}
