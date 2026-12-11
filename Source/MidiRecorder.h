#pragma once

#include "Project.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

// Gravação MIDI externa por faixa. Timestamps relativos ao playhead inicial;
// eventos por faixa, canal, tipo; note-on/note-off pareados; one take -> one apply.
class MidiRecorder
{
public:
    struct ActiveNote
    {
        int track = -1;
        int channel = 1;
        int note = 0;
        double startSec = 0.0;
        int velocity = 0;
    };

    void start (double startTimelineSec, double startWallClockMs, const std::vector<int>& midiTracksIn)
    {
        recording = true;
        startSec = juce::jmax (0.0, startTimelineSec);
        startWallMs = startWallClockMs;
        midiTracks = midiTracksIn;
        recorded.clear();
        activeNotes.clear();
    }

    bool stop() { recording = false; flushActiveNotes (currentWallMs); return ! recorded.empty(); }
    void stopAtWallClock (double stopWallClockMs) { recording = false; flushActiveNotes (stopWallClockMs); }
    bool isRecording() const { return recording; }
    double startTimeSec() const { return startSec; }

    double timelineTimeForWallClock (double wallClockMs) const
    {
        return startSec + juce::jmax (0.0, (wallClockMs - startWallMs) * 0.001);
    }

    bool acceptsTrack (int track) const
    {
        return std::find (midiTracks.begin(), midiTracks.end(), track) != midiTracks.end();
    }

    void handleMessage (int track, const juce::MidiMessage& msg, double wallClockMs, bool forceAcceptTrack = false)
    {
        if (! recording)
            return;
        if (! forceAcceptTrack && ! acceptsTrack (track))
            return;

        const double timeSec = timelineTimeForWallClock (wallClockMs);
        const int channel = juce::jlimit (1, 16, msg.getChannel() > 0 ? msg.getChannel() : 1);
        currentWallMs = wallClockMs;

        auto addEvent = [&] (int type, int data1, int data2, const std::vector<juce::uint8>& sysEx = {})
        {
            Project::MidiEvent ev;
            ev.track = track;
            ev.timeSec = timeSec;
            ev.type = type;
            ev.channel = channel;
            ev.data1 = data1;
            ev.data2 = data2;
            ev.sysEx = sysEx;
            recorded[track].push_back (ev);
        };

        if (msg.isNoteOn() && msg.getVelocity() > 0)
        {
            const int note = juce::jlimit (0, 127, msg.getNoteNumber());
            const int velocity = juce::jlimit (0, 127, (int) msg.getVelocity());
            const int key = noteKey (track, channel, note);

            // Retrigger senza note-off: fecha nota anterior.
            auto it = activeNotes.find (key);
            if (it != activeNotes.end())
            {
                emitNoteOff (it->second, timeSec);
                activeNotes.erase (it);
            }

            addEvent (0, note, velocity);   // note on

            ActiveNote active;
            active.track = track;
            active.channel = channel;
            active.note = note;
            active.startSec = timeSec;
            active.velocity = velocity;
            activeNotes[key] = active;
        }
        else if (msg.isNoteOn() || msg.isNoteOff())
        {
            const int note = juce::jlimit (0, 127, msg.getNoteNumber());
            const int velocity = msg.isNoteOn() ? 0 : juce::jlimit (0, 127, (int) msg.getVelocity());
            const int key = noteKey (track, channel, note);
            auto it = activeNotes.find (key);

            if (it != activeNotes.end())
            {
                // `lengthSec` na note-on + note-off explícita; renderer usa note-off.
                it->second = it->second;   // no-op
                for (auto rit = recorded[track].rbegin(); rit != recorded[track].rend(); ++rit)
                    if (rit->type == 0 && rit->data1 == note && rit->channel == channel
                        && std::abs (rit->timeSec - it->second.startSec) < 1.0e-6)
                    {
                        rit->lengthSec = juce::jmax (0.0, timeSec - it->second.startSec);
                        break;
                    }
                activeNotes.erase (it);
            }

            addEvent (1, note, velocity);   // note off / note on velocity0 converted
        }
        else if (msg.isController())
            addEvent (2, juce::jlimit (0,127,msg.getControllerNumber()), juce::jlimit (0,127,msg.getControllerValue()));
        else if (msg.isProgramChange())
            addEvent (3, juce::jlimit (0,127,msg.getProgramChangeNumber()), 0);
        else if (msg.isPitchWheel())
            addEvent (4, juce::jlimit (0,16383,msg.getPitchWheelValue()), 0);
        else if (msg.isChannelPressure())
            addEvent (5, juce::jlimit (0,127,msg.getChannelPressureValue()), 0);
        else if (msg.isAftertouch())
            addEvent (6, juce::jlimit (0,127,msg.getNoteNumber()), juce::jlimit (0,127,msg.getAfterTouchValue()));
        else if (msg.isSysEx())
        {
            std::vector<juce::uint8> inner;
            const int n = msg.getSysExDataSize();
            inner.assign (msg.getSysExData(), msg.getSysExData() + juce::jmax (0, n));
            addEvent (7, 0, 0, inner);
        }
    }

    std::vector<Project::MidiEvent> eventsForTrack (int track, bool sort = true) const
    {
        auto it = recorded.find (track);
        if (it == recorded.end())
            return {};

        auto out = it->second;
        if (sort)
            std::stable_sort (out.begin(), out.end(),
                              [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                              {
                                  if (std::abs (a.timeSec - b.timeSec) > 1.0e-9) return a.timeSec < b.timeSec;
                                  if (a.type != b.type) return a.type < b.type;
                                  return a.data1 < b.data1;
                              });
        return out;
    }

    std::map<int, std::vector<Project::MidiEvent>> allEvents() const { return recorded; }

    void flushActiveNotes (double wallClockMs)
    {
        const double timeSec = timelineTimeForWallClock (wallClockMs);
        auto active = activeNotes;
        for (auto& kv : active)
            emitNoteOff (kv.second, timeSec);
        activeNotes.clear();
    }

private:
    static int noteKey (int track, int channel, int note)
    {
        return (track * 16 * 128) + ((channel - 1) * 128) + note;
    }

    void emitNoteOff (const ActiveNote& a, double timeSec)
    {
        Project::MidiEvent ev;
        ev.track = a.track;
        ev.timeSec = juce::jmax (a.startSec, timeSec);
        ev.type = 1;
        ev.channel = a.channel;
        ev.data1 = a.note;
        ev.data2 = 0;
        recorded[a.track].push_back (ev);

        for (auto rit = recorded[a.track].rbegin(); rit != recorded[a.track].rend(); ++rit)
            if (rit->type == 0 && rit->data1 == a.note && rit->channel == a.channel
                && std::abs (rit->timeSec - a.startSec) < 1.0e-6)
            {
                rit->lengthSec = juce::jmax (0.0, ev.timeSec - a.startSec);
                break;
            }
    }

    bool recording = false;
    double startSec = 0.0;
    double startWallMs = 0.0;
    double currentWallMs = 0.0;
    std::vector<int> midiTracks;
    std::map<int, std::vector<Project::MidiEvent>> recorded;
    std::map<int, ActiveNote> activeNotes;
};
