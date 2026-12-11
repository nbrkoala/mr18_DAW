#pragma once

#include "AtomicFile.h"
#include "Project.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

// Renderização de metrônomo somente para exportação.
// Não modifica Project::Data, faixas, clipes, regiões, arquivos de projeto ou
// configurações do metrônomo. A saída contém exatamente numSamples amostras;
// nenhuma contagem, pre-roll ou post-roll é acrescentada.
namespace MetronomeExport
{
    struct ClickEvent
    {
        juce::int64 samplePos = 0;   // relativo ao início da janela exportada
        bool downbeat = false;
    };

    struct RawClickEvent
    {
        double timeSec = 0.0;
        bool downbeat = false;
    };

    inline bool finite (double v)
    {
        return std::isfinite (v);
    }

    inline void appendEvents (std::vector<RawClickEvent>& events,
                              double startSec, double endSec,
                              double bpm, int numerator, int denominator,
                              double scanEndSec,
                              int maxEvents = 4000000)
    {
        startSec = juce::jmax (0.0, startSec);
        endSec = juce::jmax (startSec, endSec);
        scanEndSec = juce::jmax (startSec, scanEndSec);

        const double safeBpm = juce::jmax (1.0, finite (bpm) ? bpm : 120.0);
        const int safeNumerator = juce::jmax (1, numerator);
        const int safeDenominator = juce::jmax (1, denominator);

        const double quarterDur = 60.0 / safeBpm;
        const double eventBeatDur = quarterDur * (4.0 / (double) safeDenominator);

        if (! (eventBeatDur > 0.0) || ! finite (eventBeatDur))
            return;

        int eventIndex = 0;
        const double hardEnd = juce::jmin (endSec, scanEndSec);

        for (double t = startSec; t < hardEnd && events.size() < (size_t) maxEvents; t += eventBeatDur, ++eventIndex)
        {
            if (! finite (t))
                break;

            events.push_back ({ t, (eventIndex % safeNumerator) == 0 });

            // Protege contra eventBeatDur subnormal / acumulação sem avanço.
            if (t + eventBeatDur <= t)
                break;
        }
    }

    // Mesmo scheduler baseado em segmentos usado pela grade/metrônomo interno:
    // eventos são calculados a partir da timeline absoluta e só depois filtrados
    // para [windowStartSec, windowEndSec). Nada é acrescentado fora da janela.
    inline std::vector<ClickEvent> eventsInRange (const Project::Data& d,
                                                  double windowStartSec,
                                                  double windowEndSec,
                                                  double sampleRate,
                                                  juce::int64 numSamples,
                                                  double sampleOriginSec = -1.0)
    {
        std::vector<ClickEvent> out;

        windowStartSec = juce::jmax (0.0, windowStartSec);
        windowEndSec = juce::jmax (windowStartSec, windowEndSec);

        if (windowEndSec <= windowStartSec || numSamples <= 0 || sampleRate <= 0.0 || numSamples <= 0)
            return out;

        const double sampleOrigin = sampleOriginSec >= 0.0 ? sampleOriginSec : windowStartSec;

        std::vector<RawClickEvent> raw;

        if (d.tempoMap.empty())
        {
            const double bpm = juce::jmax (1.0, d.bpm);
            appendEvents (raw, 0.0, windowEndSec, bpm, d.numerator, d.denominator, windowEndSec);
        }
        else
        {
            auto pts = d.tempoMap;
            std::stable_sort (pts.begin(), pts.end(),
                              [] (const Project::TempoPoint& a, const Project::TempoPoint& b)
                              { return a.timeSec < b.timeSec; });

            for (size_t i = 0; i < pts.size(); ++i)
            {
                const auto& seg = pts[i];
                const double segStart = juce::jmax (0.0, finite (seg.timeSec) ? seg.timeSec : 0.0);
                double segEnd = (i + 1 < pts.size() && finite (pts[i + 1].timeSec))
                                    ? pts[i + 1].timeSec
                                    : windowEndSec;
                segEnd = juce::jmin (windowEndSec, juce::jmax (segStart, segEnd));

                if (segStart > windowEndSec)
                    break;

                appendEvents (raw, segStart, segEnd,
                              juce::jmax (1.0, finite (seg.bpm) ? seg.bpm : 120.0),
                              juce::jmax (1, seg.numerator),
                              juce::jmax (1, seg.denominator),
                              windowEndSec);
            }
        }

        for (const auto& ev : raw)
        {
            const double t = ev.timeSec;

            if (! finite (t))
                continue;

            if (t < windowStartSec || t >= windowEndSec)
                continue;

            const juce::int64 samplePos = (juce::int64) std::llround ((t - sampleOrigin) * sampleRate);

            if (samplePos < 0 || samplePos >= numSamples)
                continue;

            out.push_back ({ samplePos, ev.downbeat });
        }

        std::sort (out.begin(), out.end(),
                   [] (const ClickEvent& a, const ClickEvent& b) { return a.samplePos < b.samplePos; });

        // Se dois eventos caem na mesma amostra, mantém só o primeiro da grade;
        // evita duplicar clique por arredondamento/segmentos repetidos.
        out.erase (std::unique (out.begin(), out.end(),
                                [] (const ClickEvent& a, const ClickEvent& b) { return a.samplePos == b.samplePos; }),
                   out.end());

        return out;
    }

    inline void renderClicksIntoBuffer (juce::AudioBuffer<float>& buf,
                                        juce::int64 chunkStartSample,
                                        int numSamples,
                                        const std::vector<ClickEvent>& events,
                                        int numCh,
                                        double sampleRate,
                                        const juce::AudioBuffer<float>* customBuf = nullptr,
                                        double customSr = 0.0,
                                        float gain = 1.0f)
    {
        if (numSamples <= 0 || numCh <= 0 || sampleRate <= 0.0)
            return;

        const int numOutputCh = juce::jmin (numCh, buf.getNumChannels());

        if (numOutputCh <= 0 || buf.getNumSamples() < numSamples)
            return;

        const juce::int64 synthSamples = juce::jmax<juce::int64> (1, (juce::int64) std::llround (sampleRate * 0.035));
        const bool useCustom = customBuf != nullptr && customBuf->getNumSamples() > 0 && customSr > 0.0;

        const juce::int64 clickLen = useCustom
            ? juce::jmax<juce::int64> (1, (juce::int64) std::llround ((double) customBuf->getNumSamples() * sampleRate / customSr))
            : synthSamples;

        const int customNumSamples = customBuf != nullptr ? customBuf->getNumSamples() : 0;

        for (const auto& ev : events)
        {
            const juce::int64 evStart = ev.samplePos;
            const juce::int64 out0 = juce::jmax (evStart, chunkStartSample);
            const juce::int64 out1 = juce::jmin (evStart + clickLen, chunkStartSample + numSamples);

            if (out1 <= out0)
                continue;

            for (juce::int64 outPos = out0; outPos < out1; ++outPos)
            {
                const juce::int64 j = outPos - evStart;
                float s = 0.0f;

                if (useCustom)
                {
                    const double srcPos = (double) j * customSr / sampleRate;
                    const int i0 = (int) std::floor (srcPos);
                    const int i1 = juce::jmin (i0 + 1, customNumSamples - 1);

                    if (i0 < 0 || i0 >= customNumSamples || i1 < 0)
                        continue;

                    const float frac = (float) (srcPos - (double) i0);
                    s = customBuf->getSample (0, i0) * (1.0f - frac)
                      + customBuf->getSample (0, i1) * frac;
                }
                else
                {
                    const double phase = (double) j / sampleRate;
                    const double env = 1.0 - (double) j / (double) synthSamples;
                    const double freq = ev.downbeat ? 1568.0 : 1046.5;
                    s = (float) (std::sin (juce::MathConstants<double>::pi * 2.0 * freq * phase)
                                 * env * env * 0.35);
                }

                const int idx = (int) (outPos - chunkStartSample);
                if (idx < 0 || idx >= numSamples)
                    continue;

                const float v = s * gain;
                for (int ch = 0; ch < numOutputCh; ++ch)
                    buf.addSample (ch, idx, v);
            }
        }
    }

    inline bool loadCustomClick (const juce::File& file, juce::AudioBuffer<float>& buf, double& sourceSr)
    {
        buf.setSize (0, 0);
        sourceSr = 0.0;

        if (file == juce::File() || ! file.existsAsFile())
            return false;

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return false;

        sourceSr = reader->sampleRate;

        if (reader->lengthInSamples > 0x3fffffff)
            return false;

        try
        {
            buf.setSize (1, (int) reader->lengthInSamples);
            if (! reader->read (buf.getArrayOfWritePointers(), 1, 0, (int) reader->lengthInSamples))
            {
                buf.setSize (0, 0);
                sourceSr = 0.0;
                return false;
            }
        }
        catch (...)
        {
            buf.setSize (0, 0);
            sourceSr = 0.0;
            return false;
        }

        if (buf.getNumSamples() <= 0)
            return false;

        return true;
    }

    inline bool renderClickWav (const juce::File& dest,
                                const Project::Data& d,
                                double startSec,
                                double endSec,
                                double sampleRate,
                                int bits = 24,
                                const juce::File& customClickSample = juce::File(),
                                float gain = 1.0f,
                                juce::int64 numSamplesOverride = -1)
    {
        if (dest == juce::File() || sampleRate <= 0.0)
            return false;

        startSec = juce::jmax (0.0, startSec);
        endSec = juce::jmax (startSec, endSec);

        const juce::int64 numSamples = numSamplesOverride >= 0
            ? numSamplesOverride
            : (juce::int64) std::ceil ((endSec - startSec) * sampleRate);

        if (numSamples <= 0)
            return false;

        auto events = eventsInRange (d, startSec, endSec, sampleRate, numSamples);

        juce::AudioBuffer<float> customBuf;
        double customSr = 0.0;
        loadCustomClick (customClickSample, customBuf, customSr);   // vazio = som sintetizado
        const juce::AudioBuffer<float>* customPtr = customBuf.getNumSamples() > 0 ? &customBuf : nullptr;

        dest.getParentDirectory().createDirectory();

        // Atomic output `.tmp` + rename; não apagar output antigo em falha.
        const juce::File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");
        if (tmp.existsAsFile() && ! tmp.deleteFile())
            return false;

        auto stream = std::make_unique<juce::FileOutputStream> (tmp);
        if (stream->failedToOpen())
        {
            tmp.deleteFile();
            return false;
        }

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), sampleRate, 1, bits, {}, 0));

        if (writer == nullptr)
        {
            tmp.deleteFile();
            return false;
        }

        stream.release();   // writer passa a ser dono do stream

        juce::AudioBuffer<float> chunk (1, 65536);
        constexpr int chunkSize = 65536;

        for (juce::int64 pos = 0; pos < numSamples; pos += chunkSize)
        {
            const int n = (int) juce::jmin<juce::int64> (chunkSize, numSamples - pos);
            chunk.clear();
            chunk.setSize (1, n, false, true, true);   // numSamples exato no último bloco
            chunk.clear();

            // `renderClicksIntoBuffer` usa `samplePos` absoluto + chunkStart.
            // Eventos iniciados em chunks anteriores podem renderizar seu tail;
            // eventos que não se sobrepõem são ignorados internamente.
            renderClicksIntoBuffer (chunk, pos, n, events, 1, sampleRate, customPtr, customSr, gain);

            if (! writer->writeFromAudioSampleBuffer (chunk, 0, n))
            {
                writer.reset();
                tmp.deleteFile();
                return false;
            }
        }

        writer.reset();

        if (! tmp.existsAsFile() || tmp.getSize() <= 44)
        {
            tmp.deleteFile();
            return false;
        }

        if (! AtomicFile::renameReplace (tmp, dest))
        {
            tmp.deleteFile();
            return false;
        }

        return dest.existsAsFile();
    }

    inline bool mixClicksIntoWav (const juce::File& f,
                                  const std::vector<ClickEvent>& events,
                                  double sampleRate,
                                  int numCh,
                                  int bits,
                                  const juce::AudioBuffer<float>* customBuf = nullptr,
                                  double customSr = 0.0,
                                  float gain = 1.0f)
    {
        if (! f.existsAsFile() || sampleRate <= 0.0 || numCh <= 0)
            return false;

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > 0x3fffffff)
            return false;

        const int nSamples = (int) reader->lengthInSamples;
        juce::AudioBuffer<float> buf (numCh, nSamples);
        buf.clear();

        if (! reader->read (buf.getArrayOfWritePointers(), numCh, 0, nSamples))
            return false;

        renderClicksIntoBuffer (buf, 0, nSamples, events, numCh, sampleRate, customBuf, customSr, gain);

        reader.reset();

        const juce::File tmp = f.getSiblingFile (f.getFileName() + ".tmp");
        if (tmp.existsAsFile())
            tmp.deleteFile();

        auto stream = std::make_unique<juce::FileOutputStream> (tmp);
        if (stream->failedToOpen())
        {
            tmp.deleteFile();
            return false;
        }

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), sampleRate, (unsigned int) numCh, bits, {}, 0));

        if (writer == nullptr)
        {
            tmp.deleteFile();
            return false;
        }

        stream.release();

        if (! writer->writeFromAudioSampleBuffer (buf, 0, nSamples))
        {
            writer.reset();
            tmp.deleteFile();
            return false;
        }

        writer.reset();

        if (! AtomicFile::renameReplace (tmp, f))
        {
            tmp.deleteFile();
            return false;
        }

        return true;
    }
}
