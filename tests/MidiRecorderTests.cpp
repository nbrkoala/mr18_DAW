#include "MidiRecorder.h"
#include "MidiRender.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
    void check (bool ok, const char* what)
    {
        if (! ok)
        {
            std::cerr << "FAIL: " << what << std::endl;
            std::exit (1);
        }
    }

    int countType (const std::vector<Project::MidiEvent>& events, int type)
    {
        int n = 0;
        for (const auto& e : events) if (e.type == type) ++n;
        return n;
    }
}

int main()
{
    // Recording note on/off + CC + program + pitch + pressure + SysEx.
    {
        MidiRecorder rec;
        rec.start (1.0, 1000.0, { 0, 1 });

        rec.handleMessage (0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 1000.0);
        rec.handleMessage (0, juce::MidiMessage::controllerEvent (1, 7, 64), 1250.0);
        rec.handleMessage (0, juce::MidiMessage::programChange (1, 5), 1300.0);
        rec.handleMessage (0, juce::MidiMessage::pitchWheel (1, 8192), 1350.0);
        rec.handleMessage (0, juce::MidiMessage::channelPressureChange (1, 50), 1400.0);
        rec.handleMessage (0, juce::MidiMessage::aftertouchChange (1, 60, 90), 1450.0);
        rec.handleMessage (0, juce::MidiMessage::noteOff (1, 60, (juce::uint8) 0), 1500.0);
        rec.handleMessage (0, juce::MidiMessage::midiClock(), 1510.0);

        juce::uint8 sysexInner[] = { 0x7D, 0x01, 0x02 };
        rec.handleMessage (1, juce::MidiMessage::createSysExMessage (sysexInner, 3), 1200.0);

        auto events = rec.eventsForTrack (0);
        check (countType (events, 0) == 1, "note on recorded");
        check (countType (events, 1) == 1, "note off recorded");
        check (countType (events, 2) == 1, "CC recorded");
        check (countType (events, 3) == 1, "Program recorded");
        check (countType (events, 4) == 1, "Pitch recorded");
        check (countType (events, 5) == 1, "Channel pressure recorded");
        check (countType (events, 6) == 1, "Poly pressure recorded");
        check (countType (events, 7) == 0, "SysEx on other track separated");
        check (events.size() == 7, "no MIDI clock recorded");

        Project::MidiEvent on, off, cc;
        for (const auto& e : events)
        {
            if (e.type == 0) on = e;
            if (e.type == 1) off = e;
            if (e.type == 2) cc = e;
        }
        check (std::abs (on.timeSec - 1.0) < 1.0e-6, "noteOn time");
        check (std::abs (on.timeSec + on.lengthSec - 1.5) < 1.0e-6 || std::abs (on.lengthSec - 0.5) < 1.0e-6, "noteOn duration");
        check (std::abs (off.timeSec - 1.5) < 1.0e-6, "noteOff time");
        check (on.data1 == 60 && on.data2 == 100 && on.channel == 1, "noteOn payload");
        check (cc.data1 == 7 && cc.data2 == 64, "CC payload");

        auto sysEx = rec.eventsForTrack (1);
        check (sysEx.size() == 1 && sysEx[0].type == 7, "SysEx event");
        check (sysEx[0].sysEx == std::vector<juce::uint8>({ 0x7D, 0x01, 0x02 }), "SysEx inner payload");
    }

    // Active notes flushed at stop.
    {
        MidiRecorder rec;
        rec.start (0.0, 0.0, { 0 });
        rec.handleMessage (0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.0);
        rec.stopAtWallClock (500.0);
        auto events = rec.eventsForTrack (0);
        check (countType (events, 0) == 1 && countType (events, 1) == 1, "active note flushed at stop");
        check (std::abs (events[0].lengthSec - 0.5) < 1.0e-6, "active note duration flushed");
    }

    // MIDI Clock: 24 PPQN constant tempo. BPM120 quarter=.5, tick=.5/24.
    {
        Project::Data d;
        d.bpm = 120.0;

        auto evs = MidiRender::renderMidiClockRange (d, 0.0, 0.1, 48000.0, 4800);
        check (! evs.empty(), "MIDI clock events");
        // Clock at 0, 1/24 quarter etc. BPM120 tick=0.0208333
        check (std::abs (evs[0].samplePos) == 0, "clock at 0");
        if (evs.size() > 1)
        {
            const double dt = (double) (evs[1].samplePos - evs[0].samplePos) / 48000.0;
            check (std::abs (dt - 0.5 / 24.0) < 1.0e-4, "24 PPQN interval BPM120");
        }
        check (evs[0].message.isMidiClock(), "clock message type");
    }

    // MIDI Clock tempo map piecewise + Song Position conversion assumptions.
    {
        Project::Data d;
        d.tempoMap = { { 0.0, 120.0, 4,4 }, { 0.5, 240.0, 4,4 } };
        auto evs = MidiRender::renderMidiClockRange (d, 0.0, 1.0, 1000.0, 1000);
        check (! evs.empty(), "tempo map clock");
        check (std::abs (MidiRender::quarterBeatsAt (d, 0.25) - 0.5) < 1.0e-5, "quarter beats before tempo change");
        check (std::abs (MidiRender::timeForQuarterBeat (d, 0.5) - 0.25) < 1.0e-5, "inverse before tempo change");
        check (std::abs (MidiRender::quarterBeatsAt (d, 0.75) - 2.0) < 1.0e-5, "quarter beats after tempo change");
        check (std::abs (MidiRender::timeForQuarterBeat (d, 2.0) - 0.75) < 1.0e-5, "inverse after tempo change");
    }

    std::cout << "MidiRecorderTests + MidiClockTests OK" << std::endl;
    return 0;
}
