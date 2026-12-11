#include "MixRender.h"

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

    void writeMonoWav (const juce::File& f, int sr, int numSamples, float value)
    {
        if (f.existsAsFile()) f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (new juce::FileOutputStream (f));
        check (stream->openedOk(), "source stream");
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 1, 24, {}, 0));
        check (writer != nullptr, "source writer");
        stream.release();
        juce::AudioBuffer<float> buf (1, numSamples);
        buf.clear();
        buf.applyGain (value);
        // `applyGain` on clear doesn't create value; fill.
        for (int i = 0; i < numSamples; ++i) buf.setSample (0, i, value);
        check (writer->writeFromAudioSampleBuffer (buf, 0, numSamples), "source write");
        writer.reset();
    }

    juce::int64 readWavSamples (const juce::File& f, juce::AudioBuffer<float>& buf, int& sr, int& channels)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        check (reader != nullptr, "read output");
        sr = (int) reader->sampleRate; channels = (int) reader->numChannels;
        buf.setSize (channels, (int) reader->lengthInSamples);
        buf.clear();
        check (reader->read (buf.getArrayOfWritePointers(), channels, 0, (int) reader->lengthInSamples), "read output data");
        return reader->lengthInSamples;
    }
}

int main()
{
    constexpr int sr = 48000;
    const juce::File tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mr18-mix-render-tests");
    tmp.createDirectory();

    const juce::File source = tmp.getChildFile ("source.wav");
    const juce::File output = tmp.getChildFile ("mix.wav");
    const juce::File click = tmp.getChildFile ("mix-CLICK.wav");

    writeMonoWav (source, sr, sr / 10, 0.5f);   // .1s value .5

    Project::Data d;
    d.sampleRate = sr;
    d.bitDepth = 24;
    d.projectDir = tmp.getFullPathName();
    Project::Track tr; tr.name = "Audio"; tr.outputChannel = 0; d.tracks.push_back (tr);

    Project::Clip clip;
    clip.track = 0;
    clip.positionSec = 0.0;
    clip.lengthSec = 0.1;
    clip.offsetSec = 0.0;
    clip.playRate = 1.0;
    clip.gain = 1.0;
    clip.pan = 0.0;
    clip.file = source.getFullPathName();
    clip.sourceFile = source.getFullPathName();
    d.clips.push_back (clip);

    auto r = MixRender::renderMixWav (d, 0.0, 0.1, output, {}, true, true, 24, true);
    check (r.ok, r.error.isNotEmpty() ? r.error.toRawUTF8() : "render ok");

    check (d.clips[0].positionSec == 0.0 && d.clips[0].lengthSec == 0.1, "original clip time unchanged");
    check (d.clips[0].offsetSec == 0.0 && d.clips[0].playRate == 1.0, "original clip offset/playRate unchanged");
    check (d.tracks[0].muted == false && d.tracks[0].volumeDb == 0.0, "original track unchanged");

    juce::AudioBuffer<float> out;
    int outSr=0, outCh=0;
    const auto n = readWavSamples (output, out, outSr, outCh);
    check (n == 4800, "mix numSamples");
    check (outSr == sr && outCh == 2, "mix sample rate + stereo");
    check (std::abs (out.getSample (0, 100) - 0.5f) < 0.02f, "left audio sample");
    check (std::abs (out.getSample (1, 100) - 0.5f) < 0.02f, "right audio sample");

    // Verifica output CLICK separado, não mixed, exatamente mesmo intervalo.
    const juce::File clickOutput = output.getSiblingFile (output.getFileNameWithoutExtension() + "-CLICK.wav");
    (void) click;   // `renderMixWav` deriva CLICK de `dest`, não param.
    juce::AudioBuffer<float> clickBuf;
    int clickSr=0, clickCh=0;
    const auto clickN = readWavSamples (clickOutput, clickBuf, clickSr, clickCh);
    check (clickN == 4800, "CLICK numSamples");
    check (clickSr == sr && clickCh == 1, "CLICK sample rate + mono");

    // Disk check não é falso; output atomic `.tmp` removido.
    check (! tmp.getChildFile ("mix.wav.tmp").existsAsFile(), "tmp removed after rename");

    // Cancelamento deixa output `.tmp`/output final incompleto removido.
    const juce::File cancelledOut = tmp.getChildFile ("cancel.wav");
    auto rc = MixRender::renderMixWav (d, 0.0, 0.1, cancelledOut,
        [] (double, const juce::String&) { return false; });
    check (! rc.ok, "cancel result");
    check (! cancelledOut.existsAsFile(), "no partial output on cancel");
    check (! tmp.getChildFile ("cancel.wav.tmp").existsAsFile(), "no partial tmp on cancel");

    // Chunk boundary + click tail + matching output [chunkStart,chunkStart+n).
    {
        constexpr int chunk = 65536;
        juce::AudioBuffer<float> customClick (1, 2); customClick.clear();
        customClick.setSample(0,0,1.0f); customClick.setSample(0,1,1.0f);
        std::vector<MetronomeExport::ClickEvent> events;
        MetronomeExport::ClickEvent ev; ev.samplePos=chunk-1; ev.downbeat=true; events.push_back(ev);

        juce::AudioBuffer<float> first(1,1); first.clear();
        MetronomeExport::renderClicksIntoBuffer(first,chunk-1,1,events,1,sr,&customClick,sr,1.0f);
        check (std::abs(first.getSample(0,0)-1.0f)<1.0e-6f,"click first chunk sample");

        juce::AudioBuffer<float> second(1,1); second.clear();
        MetronomeExport::renderClicksIntoBuffer(second,chunk,1,events,1,sr,&customClick,sr,1.0f);
        check (std::abs(second.getSample(0,0)-1.0f)<1.0e-6f,"click tail across chunk boundary");
    }

    // `muted`, `solo`, clip pan, track pan. Original remains untouched.
    {
        auto muted=d; muted.tracks[0].muted=true;
        const juce::File mutedOut=tmp.getChildFile("muted.wav");
        auto mr=MixRender::renderMixWav(muted,0.0,0.05,mutedOut); check(mr.ok,"muted render ok");
        juce::AudioBuffer<float> mb; int msr=0,mch=0; readWavSamples(mutedOut,mb,msr,mch);
        check (std::abs(mb.getSample(0,100))<1.0e-6f && std::abs(mb.getSample(1,100))<1.0e-6f,"muted silent");

        auto pan=d; pan.clips[0].pan=-1.0; pan.tracks[0].pan=0.0;
        const juce::File panOut=tmp.getChildFile("pan.wav");
        auto pr=MixRender::renderMixWav(pan,0.0,0.05,panOut); check(pr.ok,"pan render ok");
        juce::AudioBuffer<float> pb; int psr=0,pch=0; readWavSamples(panOut,pb,psr,pch);
        check (std::abs(pb.getSample(0,100)-0.5f)<0.02f && std::abs(pb.getSample(1,100))<1.0e-6f,"clip pan left");
        check (d.clips[0].pan==0.0 && d.tracks[0].muted==false,"original pan/muted unchanged");
    }

    std::cout << "MixRenderTests OK" << std::endl;
    return 0;
}
