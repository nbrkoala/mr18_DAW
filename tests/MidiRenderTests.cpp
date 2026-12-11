#include "MidiRender.h"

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

    Project::MidiEvent event (int track, double timeSec, int type, int data1, int data2, int channel = 1)
    {
        Project::MidiEvent e;
        e.track = track;
        e.timeSec = timeSec;
        e.type = type;
        e.channel = channel;
        e.data1 = data1;
        e.data2 = data2;
        e.lengthSec = 0.01;
        return e;
    }
}

int main()
{
    constexpr double sr = 1000.0;

    Project::Data d;
    Project::Track midi;
    midi.name = "Commands";
    midi.isMidi = true;
    midi.midiChannel = 3;
    d.tracks.push_back (midi);

    d.midiEvents.push_back (event (0, 0.000, 0, 60, 100));      // note on
    d.midiEvents.push_back (event (0, 0.000, 1, 60, 0));         // note off same timestamp first
    d.midiEvents.push_back (event (0, 0.050, 2, 7, 64));         // CC
    d.midiEvents.push_back (event (0, 0.050, 3, 5, 0));          // program
    d.midiEvents.push_back (event (0, 0.100, 0, 64, 100));       // at end excluded
    {
        auto beforeExcluded = event (0, -0.001, 0, 62, 100);      // before excluded
        beforeExcluded.lengthSec = 0.0;
        d.midiEvents.push_back (beforeExcluded);
    }
    d.midiEvents.push_back (event (1, 0.010, 0, 62, 100));       // other track excluded

    auto evs = MidiRender::renderMidiRangeForTrack (d, 0, 0.0, 0.1, sr, 100, true);
    check (evs.size() == 4, "number of rendered events");
    check (evs[0].message.isNoteOff(), "note-off ordered before note-on at same timestamp");
    check (evs[0].samplePos == 0 && evs[1].samplePos == 0, "sample positions at start");
    check (evs[1].message.isNoteOn(), "note-on rendered");
    check (evs[1].message.getNoteNumber() == 60, "note number");
    check (evs[1].message.getVelocity() == 100, "note velocity");
    check (evs[1].message.getChannel() == 3, "track output channel remap");
    check (evs[2].samplePos == 50 && evs[3].samplePos == 50, "CC/program sample positions");
    check (evs[2].samplePos == 50 && evs[3].samplePos == 50, "sample positions at 50");
    check (evs[2].message.isController(), "CC rendered");
    check (evs[2].message.getControllerNumber() == 7, "CC controller");
    check (evs[2].message.getControllerValue() == 64, "CC value");
    check (evs[3].message.isProgramChange(), "program rendered");
    check (evs[3].message.getProgramChangeNumber() == 5, "program number");
    check (evs[3].message.getChannel() == 3, "program output channel");

    // Note-off emitido antes do note-on no mesmo tempo; no final [start,end),
    // evento em `end` não entra.
    check (evs.front().samplePos != 100, "no event at end");

    d.tracks[0].muted = true;
    check (MidiRender::renderMidiRangeForTrack (d, 0, 0.0, 0.1, sr, 100, true).empty(), "muted track");

    d.tracks[0].muted = false;
    d.tracks.push_back (midi);
    d.tracks[0].solo = false;
    d.tracks[1].solo = true;
    d.tracks[1].name = "Solo";
    check (MidiRender::renderMidiRangeForTrack (d, 0, 0.0, 0.1, sr, 100, true).empty(), "MIDI solo filtering");
    check (! MidiRender::renderMidiRangeForTrack (d, 1, 0.0, 0.1, sr, 100, true).empty(), "soloed MIDI track rendered");


    // Conversão persistência SysEx hex.
    {
        std::vector<juce::uint8> bytes { 0x7D, 0x01, 0x02, 0x7F };
        const juce::String hex = Project::midiBytesToHex (bytes);
        check (hex == "7D01027F", "SysEx bytes to hex");
        check (Project::midiHexToBytes (hex) == bytes, "SysEx hex to bytes");
    }

    // NoteOn `lengthSec` sintetiza note-off se não houver note-off explícito.
    {
        Project::Data lenOnly;
        Project::Track t;
        t.isMidi = true;
        lenOnly.tracks.push_back (t);
        Project::MidiEvent on = event (0, 0.010, 0, 60, 100);
        on.lengthSec = 0.050;
        lenOnly.midiEvents.push_back (on);
        auto evs = MidiRender::renderMidiRangeForTrack (lenOnly, 0, 0.0, 0.1, sr, 100, true);
        check (evs.size() == 2, "noteOn length synthetic noteOff count");
        check (evs[0].message.isNoteOn() && evs[0].samplePos == 10, "noteOn length source");
        check (evs[1].message.isNoteOff() && evs[1].samplePos == 60, "noteOn length synthetic noteOff pos");
    }

    // Eventos MIDI estendidos.
    {
        Project::Data ext;
        Project::Track t;
        t.isMidi = true;
        t.midiChannel = 4;
        ext.tracks.push_back (t);

        ext.midiEvents.push_back (event (0, 0.000, 4, 8192, 0));       // pitch bend
        ext.midiEvents[0].data1 = 8192;
        ext.midiEvents.push_back (event (0, 0.001, 5, 100, 0));         // channel pressure
        ext.midiEvents.push_back (event (0, 0.002, 6, 60, 90));         // poly pressure
        Project::MidiEvent sx = event (0, 0.003, 7, 0, 0);
        sx.sysEx = { 0x7D, 0x01, 0x02, 0x7F };
        ext.midiEvents.push_back (sx);

        auto evs = MidiRender::renderMidiRangeForTrack (ext, 0, 0.0, 0.1, sr, 100, true);
        check (evs.size() == 4, "extended event count");
        check (evs[0].message.isPitchWheel() && evs[0].message.getPitchWheelValue() == 8192, "pitch bend rendering");
        check (evs[0].message.getChannel() == 4, "pitch bend channel");
        check (evs[1].message.isChannelPressure() && evs[1].message.getChannelPressureValue() == 100, "channel pressure rendering");
        check (evs[2].message.isAftertouch() && evs[2].message.getAfterTouchValue() == 90, "poly pressure rendering");
        check (evs[2].message.getNoteNumber() == 60, "poly pressure note");
        check (evs[3].message.isSysEx(), "SysEx rendering");
        const int sysExSize = evs[3].message.getSysExDataSize();
        const int rawSize = evs[3].message.getRawDataSize();
        check (sysExSize == (int) sx.sysEx.size(), "SysEx inner size");
        check (rawSize == (int) sx.sysEx.size() + 2, "SysEx wrapped raw size");
        check (evs[3].message.getRawData()[0] == 0xF0, "SysEx start");
        check (evs[3].message.getRawData()[rawSize - 1] == 0xF7, "SysEx end");
        check (evs[3].message.getSysExData()[0] == 0x7D, "SysEx inner byte 1");
        check (evs[3].message.getSysExData()[sysExSize - 1] == 0x7F, "SysEx inner last");
    }

    // Persistência MIDI por faixa + eventos.
    {
        Project::Data saved;
        Project::Track t;
        t.name = "Commands";
        t.isMidi = true;
        t.midiOutputId = "test-output-id";
        t.midiOutput = 2;
        t.midiChannel = 7;
        t.midiInputId = "test-input-id";
        t.midiInputChannel = 4;
        t.midiThru = true;
        t.midiInputAllSources = false;
        saved.tracks.push_back (t);
        saved.midiEvents.push_back (event (0, 0.25, 2, 7, 100, 7));

        const juce::File tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                   .getChildFile ("mr18_midi_roundtrip_test.mr18");
        tmp.deleteFile();
        check (Project::save (saved, tmp), "save MIDI project");

        Project::Data loaded;
        check (Project::load (loaded, tmp), "load MIDI project");
        check (loaded.tracks.size() == 1, "loaded track count");
        check (loaded.tracks[0].isMidi, "loaded isMidi");
        check (loaded.tracks[0].midiOutputId == "test-output-id", "loaded midiOutputId");
        check (loaded.tracks[0].midiOutput == 2, "loaded legacy midiOutput");
        check (loaded.tracks[0].midiChannel == 7, "loaded midiChannel");
        check (loaded.tracks[0].midiInputId == "test-input-id", "loaded midiInputId");
        check (loaded.tracks[0].midiInputChannel == 4, "loaded midiInputChannel");
        check (loaded.tracks[0].midiThru, "loaded midiThru");
        check (! loaded.tracks[0].midiInputAllSources, "loaded midiInputAllSources");
        check (loaded.midiEvents.size() == 1, "loaded midi event count");
        check (loaded.midiEvents[0].type == 2 && loaded.midiEvents[0].data1 == 7
               && loaded.midiEvents[0].data2 == 100 && loaded.midiEvents[0].channel == 7,
               "loaded midi event payload");
        tmp.deleteFile();
    }

    std::cout << "MidiRenderTests OK" << std::endl;
    return 0;
}
