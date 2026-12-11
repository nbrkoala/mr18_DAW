#pragma once

#include "Project.h"
#include "MetronomeExport.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

// Exportação de stems alinhados: um WAV por faixa, todos começando no mesmo
// ponto e com exatamente o mesmo número de amostras, preenchidos com silêncio
// onde não há áudio. Dois escopos:
//   FullProject — janela = projeto inteiro (0 até o fim), 1 WAV/faixa.
//   PerRegion   — uma pasta por região; WAVs cortados na janela da região.
// Resultado direto em qualquer DAW, sem reposicionar nada. Clipes MIDI/clique
// de origem não são usados; uma trilha CLICK de metrônomo só para exportação
// é sempre acrescentada/mixada na saída, com exatamente a janela exportada,
// sem contagem inicial/final ou 2 compassos extras. Pan é ignorado (stem =
// canal cru); nos clipes originais gain, fades, offset, loop e playrate são aplicados.
// Sobreposições na mesma faixa: o clipe posterior vence (como no playback).
// Opcionalmente cada bloco original passa por processador externo (cadeia de
// plugins da saída da faixa, via Player::processBufferOffline); CLICK não.
struct StemExportSummary
{
    bool ok = false;
    bool processed = false;
    bool perRegion = false;
    int tracks = 0;
    int written = 0;
    int regions = 0;
    int missingClips = 0;
    int maxLatencySamples = 0;   // maior latência de cadeia compensada (0 = nada)
    juce::int64 totalSamples = 0;   // amostras do projeto completo
    double lengthSec = 0.0;         // duração do projeto completo
    double sampleRate = 0.0;
    juce::String error;
    juce::String destFolder;
};

namespace StemExport
{
    enum class Scope { FullProject, PerRegion };

    // Processa um bloco já renderizado (canal = saída da mesa da faixa).
    using Processor = std::function<void (int outputChannel, juce::AudioBuffer<float>&)>;

    // Latência declarada (amostras) da cadeia do canal. Quando o processador
    // está presente e isto retorna L > 0, o render compensa automaticamente:
    // processa L amostras de pré-roll antes da janela (áudio real da timeline,
    // ou silêncio no início do projeto), atrasa a saída em L por um FIFO e
    // descarta o excesso — a stem sai alinhada ao tempo original.
    using LatencyProvider = std::function<int (int outputChannel)>;

    inline juce::String sanitizeName (juce::String s)
    {
        for (auto bad : { '/', '\\', ':', '*', '?', '"', '<', '>', '|', '\n', '\r', '\t' })
            s = s.replaceCharacter (bad, '_');

        return s.trim();
    }

    inline juce::File uniqueChild (const juce::File& dir, const juce::String& fileName)
    {
        juce::File f = dir.getChildFile (fileName);

        if (! f.exists())
            return f;

        const juce::String stem = fileName.upToLastOccurrenceOf (".", false, false);
        const juce::String ext = fileName.fromLastOccurrenceOf (".", false, false);
        int n = 2;

        while (true)
        {
            f = dir.getChildFile (stem + "_" + juce::String (n++) + (ext.isNotEmpty() ? "." + ext : juce::String()));
            if (! f.exists()) break;
            if (n > 9999) break;
        }

        return f;
    }

    struct ClipData
    {
        juce::AudioBuffer<float> buffer;   // até 2 canais, SR nativa do arquivo
        double fileSr = 0.0;
        bool ok = false;
    };

    // regionIds vazio = todas as regiões (PerRegion); senão só as listadas,
    // mantendo a numeração global (ordem da timeline) no nome das pastas.
    inline StemExportSummary exportStems (const Project::Data& input, const juce::File& destDirIn,
                                          const Processor& processor, Scope scope = Scope::FullProject,
                                          const std::vector<int>& regionIds = {},
                                          const LatencyProvider& latencyFn = {},
                                          const juce::File& metronomeSound = juce::File(),
                                          float metronomeVolumeDb = 0.0f)
    {
        StemExportSummary summary;
        const Project::Data& d = input;

        if (d.tracks.empty())
        {
            summary.error = juce::String::fromUTF8 ("Nada para exportar: o projeto não tem faixas.");
            return summary;
        }

        if (scope == Scope::PerRegion && d.regions.empty())
        {
            summary.error = juce::String::fromUTF8 ("O projeto não tem regiões para exportar.");
            return summary;
        }

        const double sr = d.sampleRate > 0.0 ? d.sampleRate : 48000.0;
        const int bits = (d.bitDepth == 16 || d.bitDepth == 32) ? d.bitDepth : 24;
        const double lengthSec = d.lengthSeconds();
        const juce::int64 totalSamples = (juce::int64) std::ceil (lengthSec * sr);

        if (totalSamples <= 0)
        {
            summary.error = juce::String::fromUTF8 ("Nada para exportar: projeto com duração zero.");
            return summary;
        }

        juce::File destDir = destDirIn;
        destDir.createDirectory();

        summary.tracks = (int) d.tracks.size();
        summary.totalSamples = totalSamples;
        summary.lengthSec = lengthSec;
        summary.sampleRate = sr;
        summary.processed = processor != nullptr;
        summary.perRegion = scope == Scope::PerRegion;
        summary.destFolder = destDir.getFullPathName();

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        juce::WavAudioFormat wav;
        std::set<int> missingCounted;

        auto resolveClip = [&] (const Project::Clip& c) -> juce::File
        {
            juce::File f;

            if (c.file.isNotEmpty())
                f = d.resolveMedia (c.file);

            if (! f.existsAsFile() && c.sourceFile.isNotEmpty())
                f = d.resolveMedia (c.sourceFile);

            return f;
        };

        const juce::int64 chunkSamples = juce::jmax<juce::int64> ((juce::int64) sr, (juce::int64) (sr * 10.0));

        int clickTrackIndex = -1;

        for (size_t ti = 0; ti < d.tracks.size(); ++ti)
        {
            const auto& tr = d.tracks[ti];
            if (tr.isMetronome || tr.name.equalsIgnoreCase ("CLICK"))
            {
                clickTrackIndex = (int) ti;
                break;
            }
        }

        juce::AudioBuffer<float> customClick;
        double customClickSr = 0.0;
        const bool customClickOk = MetronomeExport::loadCustomClick (metronomeSound, customClick, customClickSr);
        const juce::AudioBuffer<float>* customClickPtr = customClickOk ? &customClick : nullptr;
        const float clickGain = juce::Decibels::decibelsToGain (metronomeVolumeDb);

        // Renderiza todas as faixas na janela [winStartSec, winEndSec] p/ outDir.
        // CLICK de metrônomo é sempre acrescentado/mixado somente nesta saída;
        // nenhuma faixa ou clipe é acrescentado ao projeto.
        auto renderWindow = [&] (double winStartSec, double winEndSec, const juce::File& outDir) -> bool
        {
            const juce::int64 winStart = (juce::int64) std::floor (winStartSec * sr);
            const juce::int64 winEnd = (juce::int64) std::ceil (winEndSec * sr);

            if (winEnd <= winStart)
                return true;

            outDir.createDirectory();

            const juce::int64 numSamples = winEnd - winStart;
            const double winStartSecSample = (double) winStart / sr;
            const auto clickEvents = MetronomeExport::eventsInRange (d, winStartSec, winEndSec, sr, numSamples,
                                                                     winStartSecSample);
            bool clickRendered = false;

            for (size_t ti = 0; ti < d.tracks.size(); ++ti)
            {
                const auto& tr = d.tracks[ti];

                // Índices dos clipes de áudio desta faixa, em ordem de posição.
                std::vector<int> clipIdx;

                for (int i = 0; i < (int) d.clips.size(); ++i)
                {
                    const auto& c = d.clips[(size_t) i];

                    if (c.track == (int) ti && ! c.muted && ! c.isMidi && ! c.isClick)
                        clipIdx.push_back (i);
                }

                std::sort (clipIdx.begin(), clipIdx.end(),
                           [&] (int a, int b) { return d.clips[(size_t) a].positionSec < d.clips[(size_t) b].positionSec; });

                // Canais da stem: estéreo se algum clipe audível for estéreo.
                int numCh = 1;

                for (int idx : clipIdx)
                {
                    const juce::File f = resolveClip (d.clips[(size_t) idx]);

                    if (f.existsAsFile())
                    {
                        if (auto* r = fm.createReaderFor (f))
                        {
                            if (r->numChannels >= 2)
                                numCh = 2;

                            delete r;
                        }
                    }
                }

                juce::String base = sanitizeName (tr.name);

                if (base.isEmpty())
                    base = "faixa";

                const juce::String fileName = juce::String ((int) ti + 1).paddedLeft ('0', 2) + "-" + base + ".wav";
                const juce::File outFile = uniqueChild (outDir, fileName);

                auto stream = std::make_unique<juce::FileOutputStream> (outFile);

                if (! stream->openedOk())
                {
                    summary.error = juce::String::fromUTF8 ("Não foi possível criar ") + outFile.getFullPathName();
                    return false;
                }

                std::unique_ptr<juce::AudioFormatWriter> writer (
                    wav.createWriterFor (stream.release(), sr, (unsigned int) numCh, bits, {}, 0));

                if (writer == nullptr)
                {
                    summary.error = juce::String::fromUTF8 ("Não foi possível criar o WAV de ") + outFile.getFullPathName();
                    return false;
                }

                std::map<int, ClipData> cache;   // índice do clipe -> áudio carregado

                auto loadClip = [&] (int idx) -> const ClipData&
                {
                    auto it = cache.find (idx);

                    if (it != cache.end())
                        return it->second;

                    ClipData cd;
                    const auto& c = d.clips[(size_t) idx];
                    const juce::File f = resolveClip (c);

                    if (f.existsAsFile())
                    {
                        if (auto* r = fm.createReaderFor (f))
                        {
                            cd.fileSr = r->sampleRate;
                            const int useCh = juce::jmin (2, (int) r->numChannels);
                            const juce::int64 wantedSamples = r->lengthInSamples;

                            // Arquivo >2^31 amostras não pode virar (int) negativo;
                            // alocação gigante (bad_alloc) vira clipe ilegível, não crash.
                            if (wantedSamples >= 0 && wantedSamples <= 0x3fffffff)
                            {
                                try
                                {
                                    cd.buffer.setSize (useCh, (int) wantedSamples);
                                    cd.ok = r->read (cd.buffer.getArrayOfWritePointers(), useCh, 0,
                                                     (int) wantedSamples) > 0
                                            || wantedSamples == 0;
                                }
                                catch (...)
                                {
                                    cd.buffer.setSize (useCh, 0);
                                    cd.ok = false;
                                }
                            }

                            delete r;
                        }
                    }

                    if (cd.buffer.getNumSamples() == 0)
                        cd.ok = false;

                    if (! cd.ok && missingCounted.count (idx) == 0)
                    {
                        missingCounted.insert (idx);
                        ++summary.missingClips;
                    }

                    return cache.emplace (idx, std::move (cd)).first->second;
                };

                // Latência da cadeia desta faixa: processa [winStart-L, winEnd+L)
                // (pré-roll p/ o estado do plugin + cauda) e, na escrita, desconta
                // o atraso L do plugin — sem isso a saída sai deslocada de ~2L.
                const int latency = (processor != nullptr && latencyFn)
                                        ? juce::jlimit (0, (int) (sr * 10.0), latencyFn (tr.outputChannel))
                                        : 0;
                summary.maxLatencySamples = juce::jmax (summary.maxLatencySamples, latency);

                const juce::int64 procStart = winStart - latency;
                const juce::int64 procEnd = winEnd + latency;

                juce::AudioBuffer<float> chunk ((int) numCh,
                                                (int) juce::jmin (chunkSamples, procEnd - procStart));

                for (juce::int64 cs = procStart; cs < procEnd; cs += chunkSamples)
                {
                    const juce::int64 n = juce::jmin (chunkSamples, procEnd - cs);
                    const double t0 = (double) cs / sr;
                    const double t1 = (double) (cs + n) / sr;

                    chunk.setSize ((int) numCh, (int) n, false, true, true);
                    chunk.clear();

                    // Descarrega clipes que terminaram antes deste bloco.
                    for (auto it = cache.begin(); it != cache.end();)
                    {
                        const auto& c = d.clips[(size_t) it->first];

                        if (c.positionSec + c.lengthSec <= t0)
                            it = cache.erase (it);
                        else
                            ++it;
                    }

                    float* out0 = chunk.getWritePointer (0);
                    float* out1 = numCh >= 2 ? chunk.getWritePointer (1) : nullptr;

                    for (int idx : clipIdx)
                    {
                        const auto& c = d.clips[(size_t) idx];
                        const double cEnd = c.positionSec + c.lengthSec;

                        if (cEnd <= t0 || c.positionSec >= t1)
                            continue;

                        const ClipData& cd = loadClip (idx);

                        if (! cd.ok || cd.fileSr <= 0.0)
                            continue;

                        const double rate = c.playRate > 0.0 ? c.playRate : 1.0;
                        const juce::int64 fileSamples = cd.buffer.getNumSamples();
                        const float* in0 = cd.buffer.getReadPointer (0);
                        const float* in1 = cd.buffer.getNumChannels() >= 2 ? cd.buffer.getReadPointer (1) : nullptr;

                        const juce::int64 i0 = juce::jmax (cs, (juce::int64) std::floor (c.positionSec * sr));
                        const juce::int64 i1 = juce::jmin (cs + n, (juce::int64) std::ceil (cEnd * sr));

                        for (juce::int64 i = i0; i < i1; ++i)
                        {
                            const double tSec = (double) i / sr;
                            double g = c.gain;

                            if (c.fadeInSec > 0.0 && tSec < c.positionSec + c.fadeInSec)
                                g *= juce::jmax (0.0, (tSec - c.positionSec) / c.fadeInSec);

                            if (c.fadeOutSec > 0.0 && tSec > cEnd - c.fadeOutSec)
                                g *= juce::jmax (0.0, (cEnd - tSec) / c.fadeOutSec);

                            if (g == 0.0)
                                continue;

                            double srcPos = (c.offsetSec + (tSec - c.positionSec) * rate) * cd.fileSr;

                            if (c.loop)
                            {
                                // Loop dentro do trecho [offsetSec, fim do arquivo]
                                // (não desde o sample 0, como o fmod puro fazia).
                                const double offSamples = c.offsetSec * cd.fileSr;
                                const double loopLen = (double) fileSamples - offSamples;

                                if (loopLen > 0.0)
                                {
                                    srcPos = offSamples + std::fmod (srcPos - offSamples, loopLen);
                                    if (srcPos < offSamples)
                                        srcPos += loopLen;
                                }
                            }

                            if (! (srcPos >= 0.0) || srcPos >= (double) fileSamples)
                                continue;

                            const juce::int64 j = (juce::int64) std::floor (srcPos);
                            const float frac = (float) (srcPos - (double) j);
                            const juce::int64 j1 = juce::jmin (j + 1, fileSamples - 1);

                            const float l = in0[j] + (in0[j1] - in0[j]) * frac;
                            const float r = in1 != nullptr ? in1[j] + (in1[j1] - in1[j]) * frac : l;
                            const int o = (int) (i - cs);

                            if (numCh >= 2)
                            {
                                out0[o] = l * (float) g;
                                out1[o] = r * (float) g;
                            }
                            else
                            {
                                out0[o] = (in1 != nullptr ? (l + r) * 0.5f : l) * (float) g;
                            }
                        }
                    }

                    if (processor != nullptr)
                        processor (tr.outputChannel, chunk);

                    if (latency > 0)
                    {
                        // O plugin atrasa a saída em `latency` amostras: a saída
                        // processada do instante T está `latency` amostras à
                        // frente no chunk. Grava só o que cai em [winStart, winEnd)
                        // já descontando esse atraso (o pré-roll cobre as bordas).
                        const juce::int64 k0 = juce::jlimit<juce::int64> (0, n, winStart - cs + latency);
                        const juce::int64 k1 = juce::jlimit<juce::int64> (0, n, winEnd - cs + latency);

                        if (k1 > k0
                            && ! writer->writeFromAudioSampleBuffer (chunk, (int) k0, (int) (k1 - k0)))
                        {
                            summary.error = juce::String::fromUTF8 ("Falha ao escrever arquivo WAV (disco cheio ou sem permissão).");
                            return false;
                        }
                    }
                    else
                    {
                        if (! writer->writeFromAudioSampleBuffer (chunk, 0, (int) n))
                        {
                            summary.error = juce::String::fromUTF8 ("Falha ao escrever arquivo WAV (disco cheio ou sem permissão).");
                            return false;
                        }
                    }
                }

                writer.reset();   // flush + fecha o WAV

                if ((int) ti == clickTrackIndex)
                {
                    if (! MetronomeExport::mixClicksIntoWav (outFile, clickEvents, sr, numCh, bits,
                                                             customClickPtr, customClickSr, clickGain))
                    {
                        summary.error = juce::String::fromUTF8 ("Falha ao renderizar a trilha CLICK de metrônomo.");
                        return false;
                    }

                    clickRendered = true;
                }

                ++summary.written;
            }

            // Projetos sem faixa CLICK permanente recebem uma saída só para
            // exportação; nada é acrescentado ao projeto.
            if (! clickRendered)
            {
                juce::String fileName = juce::String ((int) d.tracks.size() + 1).paddedLeft ('0', 2) + "-CLICK.wav";
                const juce::File outFile = uniqueChild (outDir, fileName);

                if (! MetronomeExport::renderClickWav (outFile, d, winStartSec, winEndSec, sr, bits,
                                                       metronomeSound, clickGain, numSamples))
                {
                    summary.error = juce::String::fromUTF8 ("Falha ao renderizar a trilha CLICK de metrônomo.");
                    return false;
                }

                ++summary.written;
            }

            return true;
        };

        if (scope == Scope::PerRegion)
        {
            std::vector<Project::Region> regs = d.regions;
            std::sort (regs.begin(), regs.end(),
                       [] (const Project::Region& a, const Project::Region& b) { return a.startSec < b.startSec; });

            const std::set<int> wanted (regionIds.begin(), regionIds.end());

            for (size_t ri = 0; ri < regs.size(); ++ri)
            {
                auto& r = regs[ri];

                if (r.endSec <= r.startSec)
                    continue;

                if (! wanted.empty() && wanted.count (r.id) == 0)
                    continue;

                juce::String rname = sanitizeName (r.name);
                if (rname.isEmpty())
                    rname = "regiao";

                // Numeração global (ordem da timeline), mesmo com filtro.
                const juce::File subDir = uniqueChild (destDir,
                                                       juce::String ((int) ri + 1).paddedLeft ('0', 2) + "-" + rname);

                if (! renderWindow (r.startSec, r.endSec, subDir))
                    return summary;

                ++summary.regions;
            }

            if (summary.regions == 0)
            {
                summary.error = juce::String::fromUTF8 ("Nenhuma região selecionada para exportar.");
                return summary;
            }
        }
        else
        {
            if (! renderWindow (0.0, lengthSec, destDir))
                return summary;
        }

        summary.ok = true;
        return summary;
    }
}
