#include "Project.h"
#include "StemExport.h"
#include "CakewalkExport.h"
#include "RppExport.h"
#include "MetronomeExport.h"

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

    juce::int64 wavLength (const juce::File& f, int& sr, int& ch)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        check (reader != nullptr, "wav reader");
        sr=(int) reader->sampleRate; ch=(int) reader->numChannels;
        return reader->lengthInSamples;
    }

    void writeSilence (const juce::File& f, int sr, int numSamples)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (new juce::FileOutputStream (f));
        check (stream->openedOk(), "source output");
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 1, 24, {}, 0));
        check (writer != nullptr, "source writer");
        stream.release();
        juce::AudioBuffer<float> buf (1, numSamples); buf.clear();
        check (writer->writeFromAudioSampleBuffer (buf, 0, numSamples), "source write");
        writer.reset();
    }

    bool anySample (const juce::File& f)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr || reader->lengthInSamples <= 0) return false;
        const int n = (int) juce::jmin<juce::int64> (reader->lengthInSamples, 48000);
        const int ch = (int) juce::jmax (1, juce::jmin (2, (int) reader->numChannels));
        juce::AudioBuffer<float> buf (ch, n); buf.clear();
        if (! reader->read (buf.getArrayOfWritePointers(), ch, 0, n)) return false;
        for (int c=0;c<ch;++c)
            for (int i=0;i<n;++i)
                if (std::abs (buf.getSample(c,i)) > 1.0e-5f) return true;
        return false;
    }

    Project::Data makeProject (const juce::File& tmp, const juce::File& source)
    {
        Project::Data d;
        d.name = "ExportTest";
        d.sampleRate = 48000;
        d.bitDepth = 24;
        d.bpm = 120;
        d.numerator=4; d.denominator=4;
        d.projectDir=tmp.getFullPathName();

        Project::Track click; click.name="CLICK"; click.isMetronome=true; click.inputChannel=-1; click.outputChannel=-1; d.tracks.push_back(click);
        Project::Track audio; audio.name="Audio"; audio.outputChannel=0; d.tracks.push_back(audio);

        Project::Clip c;
        c.track=1; c.positionSec=0.0; c.lengthSec=0.1; c.offsetSec=0.0; c.playRate=1.0;
        c.file=source.getFullPathName(); c.sourceFile=source.getFullPathName(); c.name="source.wav";
        d.clips.push_back(c);
        return d;
    }
}

int main()
{
    const juce::File tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mr18-export-regression");
    tmp.createDirectory();
    const juce::File source = tmp.getChildFile ("source.wav");
    if (! source.existsAsFile()) writeSilence (source, 48000, 4800);

    auto d = makeProject (tmp, source);

    // Snapshot original fields to verify no mutation.
    const double originalPos=d.clips[0].positionSec;
    const double originalLen=d.clips[0].lengthSec;
    const double originalOffset=d.clips[0].offsetSec;
    const double originalRate=d.clips[0].playRate;
    const auto originalFile=d.clips[0].file;
    const auto originalSource=d.clips[0].sourceFile;
    const double originalVolume=d.tracks[1].volumeDb;
    const bool originalMuted=d.tracks[1].muted;

    // Stem full project.
    {
        const juce::File out=tmp.getChildFile("stems-full"); out.deleteRecursively(); out.createDirectory();
        auto summary=StemExport::exportStems (d,out,nullptr);
        check (summary.ok, summary.error.isNotEmpty()?summary.error.toRawUTF8():"stems full ok");
        check (summary.written >= 2, "stems full CLICK + audio + generated count");

        bool clickFound=false;
        for (auto& f : out.findChildFiles(juce::File::findFiles,false,"*CLICK*.wav"))
        {
            clickFound=true;
            int sr=0,ch=0; auto n=wavLength(f,sr,ch);
            check (n==4800, "stems CLICK numSamples");
            check (sr==48000, "stems CLICK sample rate");
            check (anySample(f), "stems CLICK rendered metronome");
        }
        check (clickFound, "stems CLICK output");
    }

    // Stem per region.
    {
        Project::Region r; r.id=1; r.name="Trecho"; r.startSec=0.0; r.endSec=0.1; r.bpm=120; d.regions.push_back(r);
        const juce::File out=tmp.getChildFile("stems-region"); out.deleteRecursively(); out.createDirectory();
        auto summary=StemExport::exportStems (d,out,nullptr,StemExport::Scope::PerRegion,{1});
        check (summary.ok, summary.error.isNotEmpty()?summary.error.toRawUTF8():"stems per region ok");
        check (summary.regions==1, "stems per region count");

        bool clickFound=false;
        for (auto& dir : out.findChildFiles(juce::File::findDirectories,false))
            for (auto& f : dir.findChildFiles(juce::File::findFiles,false,"*CLICK*.wav"))
            {
                clickFound=true;
                int sr=0,ch=0; auto n=wavLength(f,sr,ch);
                check (n==4800, "region CLICK numSamples");
                check (anySample(f), "region CLICK rendered");
            }
        check (clickFound, "region CLICK output");
        d.regions.clear();
    }

    // Cakewalk full.
    {
        const juce::File out=tmp.getChildFile("cakewalk"); out.deleteRecursively(); out.createDirectory();
        auto result=CakewalkExport::exportPackage (d,out,0.0,0.1,{}, [] (double, const juce::String&) { return true; });
        check (result.ok, result.message.isNotEmpty()?result.message.toRawUTF8():"cakewalk ok");

        // Find generated package.
        bool clickFound=false;
        for (auto& dir : out.findChildFiles(juce::File::findDirectories,false,"*Cakewalk*"))
            for (auto& f : dir.findChildFiles(juce::File::findFiles,false,"*CLICK.wav"))
            {
                clickFound=true;
                int sr=0,ch=0; auto n=wavLength(f,sr,ch);
                check (n==4800, "Cakewalk CLICK numSamples");
                check (anySample(f), "Cakewalk CLICK rendered");
                check (dir.getChildFile("Mapa de tempo e marcadores.mid").existsAsFile(), "Cakewalk MIDI");
                check (dir.getChildFile("LEIA-ME.txt").existsAsFile(), "Cakewalk readme");
            }
        check (clickFound, "Cakewalk CLICK output");
    }

    // RPP + CLICK output.
    {
        const juce::File rpp=tmp.getChildFile("export.rpp");
        auto summary=RppExport::exportProject (d,rpp,true);
        check (summary.ok, summary.error.isNotEmpty()?summary.error.toRawUTF8():"rpp ok");
        check (rpp.existsAsFile(), "rpp output");

        bool clickAudio=false;
        const juce::File audioDir=tmp.getChildFile("Audio");
        for (auto& f : audioDir.findChildFiles(juce::File::findFiles,false,"CLICK*.wav"))
        {
            clickAudio=true;
            int sr=0,ch=0; auto n=wavLength(f,sr,ch);
            check (n==4800, "RPP CLICK numSamples");
            check (anySample(f), "RPP CLICK rendered");
        }
        check (clickAudio, "RPP CLICK audio output");

        const auto text=rpp.loadFileAsString();
        check (text.contains("NAME \"CLICK\""), "RPP CLICK track");
        check (text.contains("SOURCE WAVE"), "RPP wave source");
    }

    // Original fields unchanged + no output-only CLICK track added.
    check (d.clips[0].positionSec==originalPos, "original position unchanged");
    check (d.clips[0].lengthSec==originalLen, "original length unchanged");
    check (d.clips[0].offsetSec==originalOffset, "original offset unchanged");
    check (d.clips[0].playRate==originalRate, "original playRate unchanged");
    check (d.clips[0].file==originalFile, "original file unchanged");
    check (d.clips[0].sourceFile==originalSource, "original source unchanged");
    check (d.tracks[1].volumeDb==originalVolume, "original volume unchanged");
    check (d.tracks[1].muted==originalMuted, "original muted unchanged");
    check (d.tracks.size()==2, "no output-only CLICK track added");
    check (d.tracks[0].name=="CLICK" && !d.tracks[0].isMidi, "existing CLICK unchanged");

    // Project round trip + `CLICK` output type fields + `midi` separate.
    {
        // Metadados do projeto persistem no .mr18.
        d.artist = "Artista Teste"; d.genre = "Rock"; d.comment = "Comentario do projeto";

        // Mensagens MIDI de envio rápido persistem no .mr18 (com e sem SysEx).
        Project::MidiEvent sendMsg;
        sendMsg.track = 1; sendMsg.timeSec = 2.5; sendMsg.type = 2; sendMsg.channel = 3;
        sendMsg.channelMask = (1 << 0) | (1 << 2) | (1 << 4);   // canais 1,3,5
        sendMsg.data1 = 7; sendMsg.data2 = 99;
        d.tracks[1].midiSendMessages.push_back (sendMsg);
        Project::MidiEvent sysExMsg;
        sysExMsg.track = 1; sysExMsg.timeSec = 4.0; sysExMsg.type = 7; sysExMsg.channel = 1;
        sysExMsg.sysEx = { 0x01, 0x02, 0x7F };
        d.tracks[1].midiSendMessages.push_back (sysExMsg);

        const juce::File pf=tmp.getChildFile("roundtrip.mr18");
        check (Project::save(d,pf), "project save");
        Project::Data loaded;
        check (Project::load(loaded,pf), "project load");
        check (loaded.tracks.size()==d.tracks.size(), "project tracks roundtrip");
        check (loaded.clips.size()==d.clips.size(), "project clips roundtrip");
        check (loaded.clips[0].playRate==originalRate && loaded.clips[0].offsetSec==originalOffset, "project clip fields roundtrip");
        check (loaded.artist == "Artista Teste" && loaded.genre == "Rock"
               && loaded.comment == "Comentario do projeto", "project metadata roundtrip");

        const auto& msgs = loaded.tracks[1].midiSendMessages;
        check (msgs.size()==2, "midi send messages roundtrip count");
        if (msgs.size()==2)
        {
            check (std::abs (msgs[0].timeSec-2.5) < 1.0e-9 && msgs[0].type==2 && msgs[0].channel==3
                   && msgs[0].data1==7 && msgs[0].data2==99, "midi send message fields roundtrip");
            check (msgs[0].channelMask == ((1 << 0) | (1 << 2) | (1 << 4)),
                   "midi send channel mask roundtrip");
            check (msgs[1].type==7 && msgs[1].sysEx.size()==3 && msgs[1].sysEx[2]==0x7F,
                   "midi send SysEx roundtrip");
        }
    }

    std::cout << "ProjectExportRegressionTests OK" << std::endl;
    return 0;
}
