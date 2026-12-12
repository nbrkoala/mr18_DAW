#pragma once

#include "Project.h"
#include "MetronomeExport.h"
#include "AtomicFile.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#if JUCE_MAC || JUCE_LINUX
 #include <sys/statvfs.h>
#endif

// Renderiza mix/master WAV stereo cru (sem inserts) com gain/fades/clip +
// volume/pan/muted/solo por faixa + clip pan. `CLICK`/MIDI não entram.
// Output atomico `.tmp`, rename; não marca sucesso com pacote incompleto.
namespace MixRender
{
    using ProgressFn = std::function<bool (double, const juce::String&)>;

    struct Result
    {
        bool ok = false;
        juce::String error;
        juce::String outputFile;
        juce::int64 samples = 0;
        int missingClips = 0;
    };

    // Dither TPDF (triangular) para export em 16 bits: ruído de ±1 LSB
    // (soma de duas uniformes) antes da quantização, evitando distorção de
    // correlação em passagens baixas. 24/32 bits ficam sem dither.
    struct TpdfDither
    {
        juce::uint32 state = 0x9e3779b9u;

        float nextNoise() noexcept
        {
            // xorshift32 (rápido, sem alocação; qualidade suficiente p/ dither)
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const float a = (float) (state & 0xffffff) / 16777216.0f;   // [0,1)
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const float b = (float) (state & 0xffffff) / 16777216.0f;   // [0,1)
            return (a + b - 1.0f) / 32768.0f;   // ±1 LSB p/ 16 bits
        }

        void apply (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
        {
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            {
                auto* data = buffer.getWritePointer (ch);

                for (int i = 0; i < numSamples; ++i)
                    data[i] += nextNoise();
            }
        }
    };

    inline juce::int64 availableDiskSpace (const juce::File& folder)
    {
      #if JUCE_MAC || JUCE_LINUX
        struct statvfs vfs {};
        const auto path = folder.getFullPathName().toStdString();
        if (statvfs (path.c_str(), &vfs) != 0)
            return -1;
        return (juce::int64) vfs.f_bavail * (juce::int64) vfs.f_frsize;
      #elif JUCE_WINDOWS
        // Conservador no Windows: desconhecido; caller não bloqueia se -1.
        return -1;
      #else
        return -1;
      #endif
    }

    inline juce::File resolveSource (const Project::Data& d, const Project::Clip& c)
    {
        juce::File f;
        if (c.file.isNotEmpty()) f = d.resolveMedia (c.file);
        if (! f.existsAsFile() && c.sourceFile.isNotEmpty()) f = d.resolveMedia (c.sourceFile);
        return f;
    }

    inline float trackGain (const Project::Track& t)
    {
        const double db = std::isfinite (t.volumeDb) ? t.volumeDb : 0.0;
        return juce::Decibels::decibelsToGain ((float) db);
    }

    inline float clipGain (const Project::Clip& c)
    {
        return (float) juce::jlimit (0.0, 16.0, std::isfinite (c.gain) ? c.gain : 1.0);
    }

    inline float fadeFactor (const Project::Clip& c, double tSec)
    {
        float g = 1.0f;
        const double rel = tSec - c.positionSec;
        const double len = juce::jmax (0.0, c.lengthSec);

        if (c.fadeInSec > 0.0 && rel < c.fadeInSec)
            g *= (float) juce::jmax (0.0, rel / c.fadeInSec);

        if (c.fadeOutSec > 0.0 && rel > len - c.fadeOutSec)
            g *= (float) juce::jmax (0.0, (len - rel) / c.fadeOutSec);

        return g;
    }

    struct SourceData
    {
        juce::AudioBuffer<float> buffer;
        double rate = 48000.0;
        bool ok = false;
    };

    inline Result renderMixWav (const Project::Data& d,
                                double startSec, double endSec,
                                const juce::File& destIn,
                                const ProgressFn& progress = {},
                                bool applyTrackGainPan = true,
                                bool atomicReplace = true,
                                int bits = 24,
                                bool createClick = false,
                                const juce::File& metronomeSound = juce::File(),
                                float metronomeVolumeDb = 0.0f)
    {
        Result result;

        startSec = juce::jmax (0.0, startSec);
        endSec = juce::jmax (startSec, endSec);

        if (endSec <= startSec)
        {
            result.error = juce::String::fromUTF8 ("Intervalo de renderização vazio.");
            return result;
        }

        juce::File dest = destIn;
        if (! dest.hasFileExtension ("wav")) dest = dest.withFileExtension ("wav");
        if (dest == juce::File()) { result.error = "Destino vazio."; return result; }

        const double sr = d.sampleRate > 0.0 ? d.sampleRate : 48000.0;
        const juce::int64 numSamples = (juce::int64) std::ceil ((endSec - startSec) * sr);
        result.samples = numSamples;

        if (numSamples <= 0)
        {
            result.error = juce::String::fromUTF8 ("Nada para renderizar.");
            return result;
        }

        dest.getParentDirectory().createDirectory();

        // Disk space check + output atomic temp. `numSamples * 8 + overhead`.
        const juce::int64 estimatedBytes = numSamples * 8 + 4 * 1024 * 1024;
        const juce::int64 freeSpace = availableDiskSpace (dest.getParentDirectory());
        if (freeSpace >= 0 && freeSpace < estimatedBytes + 4 * 1024 * 1024)
        {
            result.error = juce::String::fromUTF8 ("Disco cheio ou sem espaço suficiente para renderizar WAV.");
            return result;
        }

        bool anySolo = false;
        for (const auto& tr : d.tracks)
            if (tr.solo && ! tr.isFolder && ! tr.isMidi && ! tr.isMetronome)
            {
                anySolo = true;
                break;
            }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::map<std::string, SourceData> sources;   // file -> decoded source

        auto loadProjectClipSource = [&] (const Project::Clip& c) -> const SourceData*
        {
            const juce::File f = resolveSource (d, c);
            if (! f.existsAsFile()) return nullptr;

            const std::string key = f.getFullPathName().toStdString();
            auto it = sources.find (key);
            if (it != sources.end()) return it->second.ok ? &it->second : nullptr;

            SourceData sd;
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

            if (reader != nullptr && reader->lengthInSamples > 0 && reader->sampleRate > 0.0
                && reader->lengthInSamples <= 0x3fffffff)
            {
                sd.rate = reader->sampleRate;
                const int channels = juce::jmax (1, juce::jmin (2, (int) reader->numChannels));
                sd.buffer.setSize (channels, (int) reader->lengthInSamples);
                sd.ok = reader->read (sd.buffer.getArrayOfWritePointers(), channels, 0, (int) reader->lengthInSamples);
                if (! sd.ok || sd.buffer.getNumSamples() <= 0)
                {
                    sd.buffer.setSize (0,0);
                    sd.ok = false;
                }
            }

            auto inserted = sources.emplace (key, std::move (sd));
            return inserted.first->second.ok ? &inserted.first->second : nullptr;
        };

        // Clipes por faixa audível, com detecção de clipes ausentes.
        std::vector<const Project::Clip*> renderClips;
        std::map<int, float> trackGains;
        std::map<int, float> trackPans;

        for (size_t trackIndex = 0; trackIndex < d.tracks.size(); ++trackIndex)
        {
            const auto& tr = d.tracks[trackIndex];
            if (tr.isMidi || tr.isMetronome || tr.isFolder || tr.muted || (anySolo && ! tr.solo))
                continue;

            trackGains[(int) trackIndex] = applyTrackGainPan ? trackGain (tr) : 1.0f;
            trackPans[(int) trackIndex] = applyTrackGainPan ? (float) juce::jlimit (-1.0, 1.0, tr.pan) : 0.0f;
        }

        int missingClips = 0;

        for (const auto& c : d.clips)
        {
            if (c.isClick || c.isMidi || c.muted || c.missing || c.track < 0 || c.track >= (int) d.tracks.size())
                continue;
            if (trackGains.find (c.track) == trackGains.end())
                continue;
            if (c.positionSec + c.lengthSec <= startSec || c.positionSec >= endSec)
                continue;
            if (c.lengthSec <= 0.0) continue;

            renderClips.push_back (&c);

            if (loadProjectClipSource (c) == nullptr)
                ++missingClips;   // source attempted; rendering skips if unavailable
        }

        result.missingClips = missingClips;

        const juce::File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");
        if (tmp.existsAsFile()) tmp.deleteFile();

        std::unique_ptr<juce::FileOutputStream> outStream (new juce::FileOutputStream (tmp));
        if (outStream->failedToOpen())
        {
            result.error = juce::String::fromUTF8 ("Não foi possível criar output temporário WAV.");
            return result;
        }

        juce::WavAudioFormat wav;
        const int safeBits = (bits == 16 || bits == 32) ? bits : 24;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (outStream.get(), sr, 2, safeBits, {}, 0));

        if (writer == nullptr)
        {
            result.error = juce::String::fromUTF8 ("Não foi possível criar WAV writer.");
            tmp.deleteFile();
            return result;
        }

        outStream.release();

        constexpr int blockSize = 65536;
        juce::AudioBuffer<float> block (2, blockSize);
        TpdfDither dither;

        for (juce::int64 pos = 0; pos < numSamples; pos += blockSize)
        {
            if (progress && ! progress ((double) pos / (double) numSamples,
                                        juce::String::fromUTF8 ("Renderizando mix WAV...")))
            {
                writer.reset(); tmp.deleteFile(); result.error = juce::String::fromUTF8 ("Exportação cancelada."); return result;
            }

            const int n = (int) juce::jmin<juce::int64> (blockSize, numSamples - pos);
            block.clear();
            block.setSize (2, n, false, true, true);   // nota: `setSize` realoca; `clear()`; usa n no write
            block.clear();

            const double blockStart = startSec + (double) pos / sr;
            const double blockEnd = blockStart + (double) n / sr;

            for (const Project::Clip* cp : renderClips)
            {
                const auto& c = *cp;
                const double clipStart = juce::jmax (0.0, c.positionSec);
                const double clipEnd = clipStart + juce::jmax (0.0, c.lengthSec);

                if (clipEnd <= blockStart || clipStart >= blockEnd) continue;

                const SourceData* src = loadProjectClipSource (c);
                if (src == nullptr || ! src->ok || src->rate <= 0.0) continue;

                const double rate = c.playRate > 0.0 ? c.playRate : 1.0;
                const double sourceLength = (double) src->buffer.getNumSamples();
                const float* in0 = src->buffer.getReadPointer (0);
                const float* in1 = src->buffer.getNumChannels() >= 2 ? src->buffer.getReadPointer (1) : in0;

                const double ovStart = juce::jmax (blockStart, clipStart);
                const double ovEnd = juce::jmin (blockEnd, clipEnd);
                if (ovEnd <= ovStart) continue;

                const int outStart = juce::jmax (0, (int) std::floor ((ovStart - blockStart) * sr));
                const int outCount = juce::jmax (0, (int) std::ceil ((ovEnd - ovStart) * sr));
                const int count = juce::jmin (n - outStart, outCount);
                if (count <= 0 || outStart >= n) continue;

                for (int i = outStart; i < outStart + count; ++i)
                {
                    const double tSec = blockStart + (double) i / sr;
                    const double rel = tSec - c.positionSec;
                    double srcPos = (c.offsetSec + rel * rate) * src->rate;

                    if (c.loop)
                    {
                        const double offSamples = c.offsetSec * src->rate;
                        const double loopLen = sourceLength - offSamples;
                        if (loopLen > 0.0)
                        {
                            srcPos = offSamples + std::fmod (srcPos - offSamples, loopLen);
                            if (srcPos < offSamples) srcPos += loopLen;
                        }
                    }

                    if (! (srcPos >= 0.0) || srcPos >= sourceLength) continue;
                    if (! std::isfinite (srcPos)) continue;

                    const juce::int64 j = (juce::int64) std::floor (srcPos);
                    const float frac = (float) (srcPos - (double) j);
                    const juce::int64 j1 = juce::jmin (j + 1, (juce::int64) sourceLength - 1);

                    const float l = in0[j] + (in0[j1] - in0[j]) * frac;
                    const float r = in1[j] + (in1[j1] - in1[j]) * frac;
                    float gain = clipGain (c) * fadeFactor (c, tSec);
                    const auto tg = trackGains.find (c.track);
                    if (tg != trackGains.end()) gain *= tg->second;

                    float pan = 0.0f;
                    if (applyTrackGainPan)
                    {
                        pan += (float) juce::jlimit (-1.0, 1.0, c.pan);
                        auto tp = trackPans.find (c.track);
                        if (tp != trackPans.end()) pan += tp->second;   // clip pan + track pan somados clamp
                        pan = juce::jlimit (-1.0f, 1.0f, pan);
                    }

                    // Balance pan; pan=0 => L=R=1, pan=-1 => L=1 R=0, pan=1 => L=0 R=1.
                    const float lGain = pan < 0.0f ? 1.0f : 1.0f - pan;
                    const float rGain = pan > 0.0f ? 1.0f : 1.0f + pan;

                    block.addSample (0, i, l * gain * lGain);
                    block.addSample (1, i, r * gain * rGain);
                }
            }

            if (safeBits == 16)
                dither.apply (block, n);   // antes da quantização p/ 16 bits

            if (! writer->writeFromAudioSampleBuffer (block, 0, n))
            {
                writer.reset(); tmp.deleteFile(); result.error = juce::String::fromUTF8 ("Falha ao escrever WAV (disco cheio ou permissão)."); return result;
            }
        }

        if (progress && ! progress (1.0, juce::String::fromUTF8 ("Finalizando WAV...")))
        {
            writer.reset(); tmp.deleteFile(); result.error = juce::String::fromUTF8 ("Exportação cancelada."); return result;
        }

        writer.reset();

        // Verifica output temporário antes de rename.
        if (! tmp.existsAsFile() || tmp.getSize() <= 44)
        {
            tmp.deleteFile(); result.error = juce::String::fromUTF8 ("Output WAV incompleto."); return result;
        }

        // Rename atomico no mesmo volume; não `deleteFile` se falhar.
        // `atomicReplace` mantido por compatibilidade; output sempre atomico.
        juce::ignoreUnused (atomicReplace);
        if (! AtomicFile::renameReplace (tmp, dest))
        {
            tmp.deleteFile(); result.error = juce::String::fromUTF8 ("Falha ao renomear output WAV."); return result;
        }

        // `CLICK` opcional separado, nunca mixed; output `CLICK` exato também.
        if (createClick)
        {
            const juce::File clickFile = dest.getSiblingFile (dest.getFileNameWithoutExtension() + "-CLICK.wav");
            if (! MetronomeExport::renderClickWav (
                    clickFile, d, startSec, endSec, sr, safeBits, metronomeSound,
                    juce::Decibels::decibelsToGain (metronomeVolumeDb)))
            {
                result.error = juce::String::fromUTF8 ("Mix ok, mas falha ao renderizar CLICK."); return result;
            }
        }

        result.ok = true;
        result.outputFile = dest.getFullPathName();
        return result;
    }
}
