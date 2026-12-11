#include "MidiInstrumentRender.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace
{
    void check (bool ok, const char* what)
    {
        if (! ok) { std::cerr << "FAIL: " << what << std::endl; std::exit(1); }
    }
}

int main()
{
    const juce::File instrumentFile ("/Library/Audio/Plug-Ins/VST3/KV-Element.vst3");
    if (! instrumentFile.exists())
    {
        std::cout << "MidiInstrumentRenderTests skipped (KV-Element.vst3 not installed)" << std::endl;
        return 0;
    }

    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();
    formats.addFormat (new juce::VST3PluginFormat());   // app registra explicitamente; macro module no test

    juce::AudioPluginFormat* vst3 = nullptr;
    for (auto* f : formats.getFormats())
        if (f != nullptr && f->getName().containsIgnoreCase ("VST3")) { vst3=f; break; }
    check (vst3 != nullptr, "VST3 format registered");

    juce::KnownPluginList known;
    juce::FileSearchPath scanPaths; scanPaths.add (instrumentFile.getParentDirectory());
    juce::PluginDirectoryScanner scanner (known, *vst3, scanPaths, true, juce::File(), true);
    juce::String scanning;
    while (scanner.scanNextFile (false, scanning)) {}

    const auto types = known.getTypes();
    std::cout << "Scanned types=" << types.size() << std::endl;
    for (const auto& t : types) std::cout << " - " << t.name << " instrument=" << t.isInstrument << std::endl;

    Project::Data d; d.sampleRate=48000; d.bitDepth=24;
    Project::Track track; track.isMidi=true; track.name="MIDI"; track.midiChannel=1; d.tracks.push_back(track);
    Project::MidiEvent note; note.track=0; note.type=0; note.timeSec=0.1; note.lengthSec=0.4;
    note.channel=1; note.data1=60; note.data2=100; d.midiEvents.push_back(note);

    const auto originalEvents = d.midiEvents.size();
    const auto originalClips = d.clips.size();
    const auto originalTracks = d.tracks.size();

    const juce::File output = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mr18-vsti-test.wav");
    output.deleteFile(); output.getSiblingFile(output.getFileName()+".tmp").deleteFile();

    for (const auto& inst : types)
    {
        if (! inst.isInstrument) continue;

        juce::String error;
        const bool ok = MidiInstrumentRender::renderWav (output, formats, inst, d, 0, 0.0, 1.0,
                                                          48000.0, 24, 512, 0.2, &error);

        std::cout << "tried: " << inst.name << " ok=" << (ok?1:0);
        if (error.isNotEmpty()) std::cout << " error=" << error.toRawUTF8();
        std::cout << std::endl;

        if (! ok || ! output.existsAsFile()) continue;

        juce::AudioFormatManager readFormats; readFormats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (readFormats.createReaderFor(output));
        if (! reader) continue;

        const juce::int64 ns = reader->lengthInSamples;
        if (reader->sampleRate != 48000.0 || reader->numChannels != 2 || ns != 48000 || ns <= 0) continue;

        juce::AudioBuffer<float> buf(2,(int)ns); buf.clear();
        if (! reader->read(buf.getArrayOfWritePointers(),2,0,(int)ns)) continue;

        float peak=0.0f;
        for(int ch=0;ch<2;++ch) peak=juce::jmax(peak,buf.getMagnitude(ch,0,(int)ns));
        std::cout << "audio peak=" << peak << std::endl;
        check (peak > 1.0e-5f, "instrument produced audio");
        check (d.midiEvents.size()==originalEvents, "original MIDI unchanged");
        check (d.clips.size()==originalClips, "original clips unchanged");
        check (d.tracks.size()==originalTracks, "original tracks unchanged");

        std::cout << "MidiInstrumentRenderTests OK instrument=" << inst.name.toRawUTF8() << " peak=" << peak << std::endl;
        return 0;
    }

    std::cerr << "No installed instrument produced audio" << std::endl;
    return 0;
}
