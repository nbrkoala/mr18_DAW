#pragma once

#include "Utf8Trans.h"
#include "Project.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <atomic>
#include <map>
#include <vector>
#include <cmath>

// Fonte de áudio da timeline: mistura TODOS os clipes do projeto, com
// posição/offset/playrate/fades/ganho/mute/loop, mute/solo/volume/pan por faixa
// e roteamento para as 18 saídas USB (ou L/R master).
//
// É uma PositionableAudioSource para ser envolvida por BufferingAudioSource:
// a leitura de arquivo acontece na thread de buffer, nunca na thread de áudio.
class TimelineSource : public juce::PositionableAudioSource
{
public:
    TimelineSource (const Project::Data& projectToUse, juce::AudioFormatManager& formatManager)
        : project (projectToUse), formats (formatManager)
    {
        openReaders();
        rebuildClickMap();
        rebuildTrackState();
    }

    ~TimelineSource() override
    {
        releaseResources();
    }

    //==========================================================================
    void prepareToPlay (int samplesPerBlockExpected, double newSampleRate) override
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        blockSize = juce::jmax (1, samplesPerBlockExpected);

        const int scratchSize = juce::jmax (4096, blockSize * 8 + 8);
        scratch.setSize (2, scratchSize, false, true, true);
    }

    void releaseResources() override
    {
        readers.clear();
    }

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        info.clearActiveBufferRegion();

        if (info.buffer == nullptr || info.numSamples <= 0)
            return;

        int remaining = info.numSamples;
        int offset = 0;

        while (remaining > 0)
        {
            const int64 total = getTotalLength();

            if (loopEnabled.load() && loopEndSamples > loopStartSamples)
            {
                if (position >= loopEndSamples)
                    position = loopStartSamples;

                const int64 available = loopEndSamples - position;

                if (available <= 0)
                {
                    position = loopStartSamples;
                    continue;
                }

                const int chunk = (int) juce::jmin<int64> (remaining, available);
                renderChunk (info, position, chunk, offset);
                position += chunk;
                offset += chunk;
                remaining -= chunk;
            }
            else
            {
                if (total > 0 && position >= total)
                    break;

                int chunk = remaining;

                if (total > 0)
                    chunk = (int) juce::jmin<int64> (chunk, total - position);

                renderChunk (info, position, chunk, offset);
                position += chunk;
                offset += chunk;
                remaining -= chunk;

                if (total > 0 && position >= total)
                    break;
            }
        }
    }

    void setNextReadPosition (int64 newPosition) override
    {
        position = juce::jmax<int64> (0, newPosition);
    }

    int64 getNextReadPosition() const override { return position; }

    int64 getTotalLength() const override
    {
        const double len = juce::jmax (project.lengthSeconds(), projectLengthOverride.load());
        return (int64) (len * sampleRate);
    }

    bool isLooping() const override { return false; }

    //==========================================================================
    // Sem setProject: mutar `project`/`readers` sem sincronizar com a thread
    // de leitura era um risco latente (nenhum chamador existia). Troca de
    // projeto hoje = nova instância (ver Player::loadProject).
    void updateTrackStates (const std::vector<Project::Track>& tracks)
    {
        auto fresh = std::make_shared<RenderState>();
        fresh->tracks.reserve (tracks.size());

        for (auto& t : tracks)
        {
            TrackState ts;
            ts.muted = t.muted;
            ts.solo = t.solo;
            ts.gain = (float) juce::Decibels::decibelsToGain (t.volumeDb);
            ts.pan = (float) juce::jlimit (-1.0, 1.0, t.pan);
            ts.output = t.outputChannel;
            fresh->tracks.push_back (ts);

            if (t.solo)
                fresh->anySolo = true;
        }

        std::atomic_store (&trackState, std::shared_ptr<const RenderState> (fresh));
    }

    void setLoop (bool enabled, double startSec, double endSec)
    {
        loopEnabled = enabled;
        loopStartSamples = (int64) (juce::jmax (0.0, startSec) * sampleRate);
        loopEndSamples = (int64) (juce::jmax (startSec, endSec) * sampleRate);
    }

    void setClick (bool enabled, double volumeDb, int outputChannel)
    {
        clickEnabled = enabled;
        clickGain = (float) juce::Decibels::decibelsToGain (volumeDb);
        clickOutput = juce::jlimit (-2, 17, outputChannel);   // -2 = sem saída (off)
    }

    // WAV customizado do clique carregado em memória (vazio = som sintetizado).
    void setClickSound (const juce::File& file)
    {
        if (! file.existsAsFile())
        {
            std::atomic_store (&clickSample, std::shared_ptr<const juce::AudioBuffer<float>>());
            return;
        }

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0
            || reader->lengthInSamples > 0x3fffffff)   // cast (int) estouraria: clique gigante não carrega
        {
            std::atomic_store (&clickSample, std::shared_ptr<const juce::AudioBuffer<float>>());
            return;
        }

        auto buf = std::make_shared<juce::AudioBuffer<float>> (1, (int) reader->lengthInSamples);
        reader->read (buf.get(), 0, (int) reader->lengthInSamples, 0, true, false);
        std::atomic_store (&clickSample, std::shared_ptr<const juce::AudioBuffer<float>> (buf));
    }

    // Duração do clique (M-/M+). 0 = cobre o projeto + cauda.
    void setMetronomeLength (double sec)
    {
        clickEndSec = juce::jmax (0.0, sec);
        rebuildClickMap();
    }

    // Piso do comprimento da timeline (permite Play em projeto vazio).
    void setProjectLengthOverride (double sec)
    {
        projectLengthOverride = juce::jmax (0.0, sec);
    }

    // BPM global: atualiza o mapa de tempo e reconstrói o clique.
    void setProjectTempo (double newBpm)
    {
        const double b = juce::jlimit (1.0, 300.0, newBpm);
        project.bpm = b;

        // Preserva mudanças de tempo posteriores; só o tempo-base muda.
        if (! project.tempoMap.empty())
            project.tempoMap.front().bpm = b;

        rebuildClickMap();
    }

    // Aplica um mapa de tempo completo (nós de mudança de BPM).
    void setTempoMap (const std::vector<Project::TempoPoint>& map)
    {
        project.tempoMap = map;

        if (! project.tempoMap.empty())
            project.bpm = juce::jlimit (1.0, 300.0, project.tempoMap.front().bpm);

        rebuildClickMap();
    }

private:
    struct ReaderEntry
    {
        std::unique_ptr<juce::AudioFormatReader> reader;
        double sourceRate = 48000.0;
        int64 sourceLength = 0;
        int channels = 1;
    };

    struct TrackState
    {
        bool muted = false;
        bool solo = false;
        float gain = 1.0f;
        float pan = 0.0f;
        int output = 0;
    };

    struct RenderState
    {
        std::vector<TrackState> tracks;
        bool anySolo = false;
    };

    struct ClickEvent
    {
        double timeSec = 0.0;
        bool downbeat = false;
    };

    void openReaders()
    {
        readers.clear();

        for (auto& c : project.clips)
        {
            if (c.isClick || c.isMidi || c.missing || c.file.isEmpty())
                continue;

            if (readers.find (c.file) != readers.end())
                continue;

            auto f = juce::File (c.file);

            if (! f.existsAsFile())
                continue;

            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

            if (reader == nullptr)
                continue;

            ReaderEntry entry;
            entry.sourceRate = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
            entry.sourceLength = reader->lengthInSamples;
            entry.channels = (int) reader->numChannels;
            entry.reader = std::move (reader);
            readers[c.file] = std::move (entry);
        }
    }

    void rebuildTrackState()
    {
        updateTrackStates (project.tracks);
    }

    void rebuildClickMap()
    {
        auto events = std::make_shared<std::vector<ClickEvent>>();

        // Fim do clique: duração escolhida (M-/M+) ou projeto + cauda.
        // Teto de 24 h: projeto corrompido (lengthSec gigante/inf) não pode
        // fazer este loop alocar eventos sem fim na thread de mensagens.
        const double end = juce::jmin (86400.0, clickEndSec.load() > 0.0
                                                  ? clickEndSec.load()
                                                  : project.lengthSeconds() + 60.0);

        if (project.tempoMap.empty())
        {
            // Projeto interno (sem mapa de tempo): usa o BPM global do projeto.
            const double bpm = juce::jmax (1.0, project.bpm);
            const double quarterDur = 60.0 / bpm;
            const int numerator = juce::jmax (1, project.numerator);
            const int denominator = juce::jmax (1, project.denominator);
            const double eventBeatDur = quarterDur * (4.0 / (double) denominator);

            int eventIndex = 0;

            if (eventBeatDur > 0.0)
                for (double t = 0.0; t < end && events->size() < 4000000; t += eventBeatDur, ++eventIndex)
                    events->push_back ({ t, (eventIndex % numerator) == 0 });
        }
        else
        {
            for (size_t i = 0; i < project.tempoMap.size(); ++i)
            {
                const auto& seg = project.tempoMap[i];
                const double segStart = juce::jmax (0.0, seg.timeSec);
                const double segEnd = (i + 1 < project.tempoMap.size())
                                          ? project.tempoMap[(size_t) i + 1].timeSec
                                          : end;

                if (segStart > end)
                    break;

                const double bpm = juce::jmax (1.0, seg.bpm);
                const double quarterDur = 60.0 / bpm;
                const int numerator = juce::jmax (1, seg.numerator);
                const int denominator = juce::jmax (1, seg.denominator);
                const double eventBeatDur = quarterDur * (4.0 / (double) denominator);

                int eventIndex = 0;

                if (eventBeatDur > 0.0)
                    for (double t = segStart; t < segEnd && t < end && events->size() < 4000000; t += eventBeatDur, ++eventIndex)
                        events->push_back ({ t, (eventIndex % numerator) == 0 });
            }
        }

        std::atomic_store (&clickEvents, std::shared_ptr<const std::vector<ClickEvent>> (events));
    }

    //==========================================================================
    void renderChunk (const juce::AudioSourceChannelInfo& info, int64 chunkStart, int numSamples, int bufferOffset)
    {
        auto state = std::atomic_load (&trackState);

        if (state == nullptr)
            return;

        const double chunkStartSec = (double) chunkStart / sampleRate;
        const double chunkEndSec = (double) (chunkStart + numSamples) / sampleRate;

        // Buffer por faixa para NÃO somar clipes sobrepostos na mesma faixa.
        // Clipes são processados em ordem de inserção; o último (maior índice) ganha no sobreposto.
        if (trackBuf.getNumSamples() < numSamples)
            trackBuf.setSize (2, numSamples, false, false, true);

        for (size_t trackIndex = 0; trackIndex < state->tracks.size(); ++trackIndex)
        {
            const auto& ts = state->tracks[trackIndex];

            if (ts.muted || (state->anySolo && ! ts.solo))
                continue;

            if (ts.output == Project::kOutputOff)
                continue;

            // trackBuf limpo por faixa
            trackBuf.clear (0, numSamples);
            bool anyTrackClip = false;

            // processa clipes da faixa em ordem de inserção (índice crescente; último recorded por último)
            for (size_t ci = 0; ci < project.clips.size(); ++ci)
            {
                auto& clip = project.clips[ci];

                if (clip.track != (int) trackIndex)
                    continue;

                if (clip.isClick || clip.isMidi || clip.muted || clip.missing || clip.file.isEmpty())
                    continue;

                const double clipStart = clip.positionSec;
                const double clipEnd = clip.positionSec + juce::jmax (0.0, clip.lengthSec);

                if (clipEnd <= chunkStartSec || clipStart >= chunkEndSec)
                    continue;

                auto it = readers.find (clip.file);

                if (it == readers.end())
                    continue;

                auto& entry = it->second;

                if (entry.reader == nullptr || entry.sourceLength <= 0)
                    continue;

                const double startSec = juce::jmax (chunkStartSec, clipStart);
                const double endSec = juce::jmin (chunkEndSec, clipEnd);
                const int outStart = (int) std::floor ((startSec - chunkStartSec) * sampleRate);
                const int outCount = juce::jmax (0, (int) std::ceil ((endSec - startSec) * sampleRate));

                if (outStart >= numSamples || outCount <= 0)
                    continue;

                const int count = juce::jmin (outCount, numSamples - outStart);

                // last-wins: limpa o trecho antes de renderizar clipe posterior na mesma faixa
                const int clearStart = juce::jmax (0, outStart);
                const int clearEnd = juce::jmin (numSamples, outStart + count);
                if (clearEnd > clearStart)
                    trackBuf.clear (0, clearStart, clearEnd - clearStart);

                renderClipIntoSet (trackBuf, clip, entry, ts, startSec, count, outStart,
                                   ts.output == Project::kOutputMaster);
                anyTrackClip = true;
            }

            if (! anyTrackClip)
                continue;

            // somar a FAIXA no canal de saída
            for (int i = 0; i < numSamples; ++i)
            {
                const float l = trackBuf.getSample (0, i);
                const float r = trackBuf.getNumChannels() > 1 ? trackBuf.getSample (1, i) : l;

                if (ts.output == Project::kOutputMaster)
                {
                    addToOutput (info, Project::kOutputMaster, bufferOffset + i, l, r);
                }
                else
                {
                    addToOutput (info, ts.output, bufferOffset + i, l, r);
                }
            }
        }

        // Click/metrônomo: sample WAV em memória ou som sintetizado (sem clipe/arquivo na timeline).
        if (clickEnabled.load())
        {
            const int clickOut = clickOutput.load();

            if (clickOut != Project::kOutputOff)
            {
                auto events = std::atomic_load (&clickEvents);
                auto sample = std::atomic_load (&clickSample);

                if (events != nullptr)
                {
                    const int64 chunkStartSample = (int64) std::floor (chunkStartSec * sampleRate + 0.5);
                    const int synthSamples = juce::jmax (1, (int) (sampleRate * 0.035));
                    const int sampleLen = (sample != nullptr) ? sample->getNumSamples() : 0;
                    const int len = (sample != nullptr) ? sampleLen : synthSamples;
                    const float gain = clickGain.load();

                    for (auto& ev : *events)
                    {
                        const int64 evStart = (int64) std::floor (ev.timeSec * sampleRate + 0.5);
                        const int64 startRel = evStart - chunkStartSample;

                        if (startRel >= numSamples || startRel + len <= 0)
                            continue;

                        const int j0 = juce::jmax (0, (int) -startRel);
                        const int j1 = juce::jmin (len, (int) (numSamples - startRel));

                        for (int j = j0; j < j1; ++j)
                        {
                            const int pos = (int) (startRel + j);
                            float s;

                            if (sample != nullptr)
                            {
                                s = sample->getSample (0, j) * gain;
                            }
                            else
                            {
                                const double phase = (double) j / sampleRate;
                                const double env = 1.0 - (double) j / (double) synthSamples;
                                const double freq = ev.downbeat ? 1568.0 : 1046.5;
                                s = (float) (std::sin (2.0 * juce::MathConstants<double>::pi * freq * phase)
                                             * env * env * gain * 0.35);
                            }

                            addToOutput (info, clickOut, bufferOffset + pos, s, s);
                        }
                    }
                }
            }
        }
    }

    void renderClip (const juce::AudioSourceChannelInfo& info, const Project::Clip& clip,
                     const ReaderEntry& entry, const TrackState& ts,
                     double startSec, int count, int bufferOffset)
    {
        const double inc = clip.playRate * entry.sourceRate / sampleRate;

        // playRate/posições extremos (projeto corrompido) não podem virar
        // cast UB mais abaixo: sem incremento válido, este clipe não renderiza.
        if (! (inc > 0.0) || inc > 1.0e7)
            return;

        const double sourceDuration = entry.sourceLength / entry.sourceRate;
        const double loopLength = juce::jmax (0.0, sourceDuration - clip.offsetSec);

        int done = 0;

        while (done < count)
        {
            const double firstSec = startSec + (double) done / sampleRate;
            const double rel = firstSec - clip.positionSec;
            double sourceSec = clip.offsetSec + rel * clip.playRate;

            if (clip.loop && loopLength > 0.0)
                sourceSec = clip.offsetSec + std::fmod (juce::jmax (0.0, sourceSec - clip.offsetSec), loopLength);

            const int64 sourceStart = (int64) (sourceSec * entry.sourceRate);
            const double frac = sourceSec * entry.sourceRate - (double) sourceStart;

            int maxOut = count - done;
            const int scratchSamples = scratch.getNumSamples();

            if (inc > 1.0e-9)
                maxOut = juce::jmin (maxOut, (int) ((scratchSamples - 2) / inc));

            maxOut = juce::jmax (1, maxOut);

            const int needed = juce::jmax (2, (int) std::ceil (maxOut * inc) + 2);
            scratch.clear();

            if (sourceStart >= 0 && sourceStart < entry.sourceLength)
                entry.reader->read (&scratch, 0, juce::jmin (needed, scratchSamples), sourceStart,
                                    true, entry.channels > 1);

            for (int i = 0; i < maxOut; ++i)
            {
                const double p = frac + i * inc;
                const int idx = (int) p;
                const float f = (float) (p - idx);

                if (idx < 0 || idx + 1 >= scratch.getNumSamples())
                    continue;

                float l = scratch.getSample (0, idx) * (1.0f - f) + scratch.getSample (0, idx + 1) * f;
                float r = entry.channels > 1
                              ? scratch.getSample (1, idx) * (1.0f - f) + scratch.getSample (1, idx + 1) * f
                              : l;

                const double relSample = rel + (double) i / sampleRate;
                float gain = (float) clip.gain;

                if (clip.fadeInSec > 0.0 && relSample < clip.fadeInSec)
                    gain *= (float) juce::jlimit (0.0, 1.0, relSample / clip.fadeInSec);

                const double fadeOutStart = clip.lengthSec - clip.fadeOutSec;

                if (clip.fadeOutSec > 0.0 && relSample > fadeOutStart)
                    gain *= (float) juce::jlimit (0.0, 1.0, (clip.lengthSec - relSample) / clip.fadeOutSec);

                gain *= ts.gain;

                if (gain < 0.0f)
                    gain = 0.0f;

                l *= gain;
                r *= gain;

                if (ts.output == Project::kOutputMaster)
                {
                    // Pan do clipe + pan da faixa (igual-potência, estéreo).
                    const float clipPan = (float) juce::jlimit (-1.0, 1.0, clip.pan);
                    l *= std::cos ((clipPan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                    r *= std::sin ((clipPan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);

                    const float pan = ts.pan;
                    const float panL = std::cos ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                    const float panR = std::sin ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                    addToOutput (info, Project::kOutputMaster, bufferOffset + done + i, l * panL, r * panR);
                }
                else
                {
                    // Saída USB mono: mantém o sinal da faixa (sem pan estéreo).
                    addToOutput (info, ts.output, bufferOffset + done + i, l, r);
                }
            }

            done += maxOut;
        }
    }

    // Renderiza um clipe num buffer local com SET (não soma) para last-wins na faixa.
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wshadow"
    void renderClipIntoSet (juce::AudioBuffer<float>& trackBuf, const Project::Clip& clip,
                            const ReaderEntry& entry, const TrackState& ts,
                            double startSec, int count, int bufferOffset, bool applyTsPan)
    {
        const double inc = clip.playRate * entry.sourceRate / sampleRate;

        // playRate/posições extremos (projeto corrompido) não podem virar
        // cast UB mais abaixo: sem incremento válido, este clipe não renderiza.
        if (! (inc > 0.0) || inc > 1.0e7)
            return;

        const double sourceDuration = entry.sourceLength / entry.sourceRate;
        const double loopLength = juce::jmax (0.0, sourceDuration - clip.offsetSec);

        int done = 0;

        while (done < count)
        {
            const double firstSec = startSec + (double) done / sampleRate;
            const double rel = firstSec - clip.positionSec;
            double sourceSec = clip.offsetSec + rel * clip.playRate;

            if (clip.loop && loopLength > 0.0)
                sourceSec = clip.offsetSec + std::fmod (juce::jmax (0.0, sourceSec - clip.offsetSec), loopLength);

            const int64 sourceStart = (int64) (sourceSec * entry.sourceRate);
            const double frac = sourceSec * entry.sourceRate - (double) sourceStart;

            int maxOut = count - done;
            const int scratchSamples = scratch.getNumSamples();

            if (inc > 1.0e-9)
                maxOut = juce::jmin (maxOut, (int) ((scratchSamples - 2) / inc));

            maxOut = juce::jmax (1, maxOut);

            const int needed = juce::jmax (2, (int) std::ceil (maxOut * inc) + 2);
            scratch.clear();

            if (sourceStart >= 0 && sourceStart < entry.sourceLength)
                entry.reader->read (&scratch, 0, juce::jmin (needed, scratchSamples), sourceStart,
                                    true, entry.channels > 1);

            for (int i = 0; i < maxOut; ++i)
            {
                const double p = frac + i * inc;
                const int idx = (int) p;
                const float f = (float) (p - idx);

                if (idx < 0 || idx + 1 >= scratch.getNumSamples())
                    continue;

                float l = scratch.getSample (0, idx) * (1.0f - f) + scratch.getSample (0, idx + 1) * f;
                float r = entry.channels > 1
                              ? scratch.getSample (1, idx) * (1.0f - f) + scratch.getSample (1, idx + 1) * f
                              : l;

                const double relSample = rel + (double) i / sampleRate;
                float gain = (float) clip.gain;

                if (clip.fadeInSec > 0.0 && relSample < clip.fadeInSec)
                    gain *= (float) juce::jlimit (0.0, 1.0, relSample / clip.fadeInSec);

                const double fadeOutStart = clip.lengthSec - clip.fadeOutSec;

                if (clip.fadeOutSec > 0.0 && relSample > fadeOutStart)
                    gain *= (float) juce::jlimit (0.0, 1.0, (clip.lengthSec - relSample) / clip.fadeOutSec);

                gain *= ts.gain;

                if (gain < 0.0f)
                    gain = 0.0f;

                l *= gain;
                r *= gain;

                // pan do clipe
                const float clipPan = (float) juce::jlimit (-1.0, 1.0, clip.pan);
                l *= std::cos ((clipPan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                r *= std::sin ((clipPan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);

                // pan da faixa (só quando aplicável)
                if (applyTsPan)
                {
                    const float pan = ts.pan;
                    const float panL = std::cos ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                    const float panR = std::sin ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
                    l *= panL;
                    r *= panR;
                }

                setToOutput (trackBuf, bufferOffset + done + i, l, r);
            }

            done += maxOut;
        }
    }
    #pragma clang diagnostic pop

    static void setToOutput (juce::AudioBuffer<float>& buf, int sample, float left, float right)
    {
        if (sample < 0 || sample >= buf.getNumSamples())
            return;

        if (buf.getNumChannels() > 0)
            buf.setSample (0, sample, left);

        if (buf.getNumChannels() > 1)
            buf.setSample (1, sample, right);
    }

    static void addToOutput (const juce::AudioSourceChannelInfo& info, int channel,
                             int sample, float left, float right)
    {
        if (info.buffer == nullptr)
            return;

        const int numChannels = info.buffer->getNumChannels();
        const int target = info.startSample + sample;

        if (target < info.startSample || target >= info.startSample + info.numSamples)
            return;

        if (channel == Project::kOutputMaster)
        {
            if (numChannels > 0)
                info.buffer->addSample (0, target, left);

            if (numChannels > 1)
                info.buffer->addSample (1, target, right);
        }
        else if (channel >= 0 && channel < numChannels)
        {
            info.buffer->addSample (channel, target, (left + right) * 0.5f);
        }
    }

    //==========================================================================
    Project::Data project;
    juce::AudioFormatManager& formats;

    std::map<String, ReaderEntry> readers;
    juce::AudioBuffer<float> scratch;
    juce::AudioBuffer<float> trackBuf { 2, 1 };
    double sampleRate = 48000.0;
    int blockSize = 512;

    std::shared_ptr<const RenderState> trackState;
    std::shared_ptr<const std::vector<ClickEvent>> clickEvents;

    std::atomic<bool> loopEnabled { false };
    std::atomic<int64> loopStartSamples { 0 }, loopEndSamples { 0 };
    std::atomic<bool> clickEnabled { false };
    std::atomic<float> clickGain { 1.0f };
    std::atomic<int> clickOutput { 17 };
    std::atomic<double> clickEndSec { 0.0 };
    std::atomic<double> projectLengthOverride { 0.0 };
    std::shared_ptr<const juce::AudioBuffer<float>> clickSample;

    int64 position = 0;
};
