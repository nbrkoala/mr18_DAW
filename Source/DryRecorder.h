#pragma once

#include "Utf8Trans.h"
#include "Session.h"

// Grava as entradas sem nenhum processamento (som seco, direto da USB da mesa).
// Só grava as faixas que o usuário armou, com nome baseado na faixa.
// Usa AudioFormatWriter::ThreadedWriter (original JUCE) para WAV 24-bit mono válido.
// Se createUniqueFilenames=true, nomes são incrementados em vez de sobrescrever.
class DryRecorder : public AudioIODeviceCallback
{
public:
    struct TrackToRecord
    {
        int trackIndex = 0;   // índice em session.trackDefs
        int inputChannel = 0; // canal de entrada da mesa (0..17)
        String trackName;     // nome para o arquivo
    };

    //==========================================================================
    // Forma de onda AO VIVO: anel SPSC (1 escritor = thread de áudio, 1 leitor
    // = thread de UI) de picos min/max, 1 entrada a cada kLivePeakBlockSamples.
    // Sem alocação na thread de áudio (buffers pré-alocados em start());
    // leitura protegida por seqlock (seq ímpar = escrita em curso).
    static constexpr int kLivePeakBlockSamples = 256;
    static constexpr int kLivePeakCapacity = 1 << 16;   // entradas; ~349 s a 48 kHz

    struct LivePeakRing
    {
        std::vector<float> mins, maxs;              // kLivePeakCapacity entradas
        std::atomic<juce::int64> written { 0 };     // total de entradas commitadas
        std::atomic<uint32_t> seq { 0 };            // seqlock: ímpar = escrevendo
        int trackIndex = -1;

        // --- só thread de áudio ---
        float curMin = 0.0f, curMax = 0.0f;
        int curCount = 0;

        void reset (int trackIdx)
        {
            trackIndex = trackIdx;
            mins.assign ((size_t) kLivePeakCapacity, 0.0f);
            maxs.assign ((size_t) kLivePeakCapacity, 0.0f);
            written.store (0, std::memory_order_relaxed);
            seq.store (0, std::memory_order_relaxed);
            curMin = curMax = 0.0f;
            curCount = 0;
        }

        // Acumula min/max; commita a cada kLivePeakBlockSamples amostras.
        // `b` (canal R do aux estéreo), quando presente, entra no mesmo bucket.
        void push (const float* a, const float* b, int n)
        {
            for (int i = 0; i < n; ++i)
            {
                const float va = a[i];
                float lo = va, hi = va;

                if (b != nullptr)
                {
                    const float vb = b[i];
                    lo = juce::jmin (va, vb);
                    hi = juce::jmax (va, vb);
                }

                if (curCount == 0)
                {
                    curMin = lo;
                    curMax = hi;
                }
                else
                {
                    curMin = juce::jmin (curMin, lo);
                    curMax = juce::jmax (curMax, hi);
                }

                if (++curCount >= kLivePeakBlockSamples)
                    commit();
            }
        }

        void commit()
        {
            if (curCount == 0)
                return;

            const juce::int64 idx = written.load (std::memory_order_relaxed);
            const size_t slot = (size_t) ((uint64_t) idx & (uint64_t) (kLivePeakCapacity - 1));

            seq.fetch_add (1, std::memory_order_acq_rel);   // ímpar: escrevendo
            mins[slot] = curMin;
            maxs[slot] = curMax;
            seq.fetch_add (1, std::memory_order_release);   // par: estável

            written.fetch_add (1, std::memory_order_release);

            curMin = curMax = 0.0f;
            curCount = 0;
        }

        // UI: lê a entrada absoluta `entry` com o seqlock (retenta se o
        // escritor estiver commitando aquela entrada no momento).
        bool read (juce::int64 entry, float& outMin, float& outMax) const
        {
            const size_t slot = (size_t) ((uint64_t) entry & (uint64_t) (kLivePeakCapacity - 1));

            for (int tries = 0; tries < 16; ++tries)
            {
                const uint32_t s1 = seq.load (std::memory_order_acquire);

                if ((s1 & 1u) != 0u)
                    continue;

                outMin = mins[slot];
                outMax = maxs[slot];

                const uint32_t s2 = seq.load (std::memory_order_acquire);

                if (s1 == s2)
                    return true;
            }

            return false;
        }

        juce::int64 totalWritten() const { return written.load (std::memory_order_acquire); }
    };

    DryRecorder()  { writerThread.startThread(); }
    ~DryRecorder() override { stop(); writerThread.stopThread (2000); }

    bool isRecording() const { return recording.load(); }

    //==========================================================================
    // Telemetria de áudio (thread de áudio -> message thread, sem locks):
    //  - callbackGaps: lacunas entre callbacks detectadas pelo hostTime;
    //  - dropouts: blocos perdidos ao gravar (fila do ThreadedWriter cheia ou
    //    SpinLock ocupado no callback);
    //  - silêncio: amostras gravadas com pico abaixo de -60 dBFS (corridas,
    //    maior trecho e total), em amostras; a UI converte para segundos.
    //==========================================================================
    static constexpr float kSilencePeakThreshold = 0.001f;   // ~-60 dBFS

    struct Telemetry
    {
        juce::uint64 callbackGaps = 0;
        juce::uint64 dropouts = 0;
        juce::int64 recordedSamples = 0;
        juce::int64 silentRunSamples = 0;
        juce::int64 longestSilentSamples = 0;
        juce::int64 totalSilentSamples = 0;
        double sampleRate = 0.0;
    };

    Telemetry readTelemetry() const
    {
        Telemetry t;
        t.callbackGaps = callbackGapCount.load (std::memory_order_relaxed);
        t.dropouts = dropoutCount.load (std::memory_order_relaxed);
        t.recordedSamples = recSamples.load (std::memory_order_relaxed);
        t.silentRunSamples = silentRunSamples.load (std::memory_order_relaxed);
        t.longestSilentSamples = longestSilentSamples.load (std::memory_order_relaxed);
        t.totalSilentSamples = totalSilentSamples.load (std::memory_order_relaxed);
        t.sampleRate = sampleRate.load (std::memory_order_relaxed);
        return t;
    }

    // Zera os contadores (message thread; atômicos: o callback pode continuar
    // incrementando — a corrida é benigna e nunca bloqueia o áudio).
    void resetTelemetry()
    {
        callbackGapCount.store (0, std::memory_order_relaxed);
        dropoutCount.store (0, std::memory_order_relaxed);
        recSamples.store (0, std::memory_order_relaxed);
        silentRunSamples.store (0, std::memory_order_relaxed);
        longestSilentSamples.store (0, std::memory_order_relaxed);
        totalSilentSamples.store (0, std::memory_order_relaxed);
    }

    //==========================================================================
    // Leitura (thread de UI) dos picos ao vivo de uma faixa gravada.
    // Copia as entradas absolutas [firstEntry, lastEntry) p/ outMin/outMax
    // (redimensiona; entradas já sobrescritas no anel são descartadas).
    // Retorna false se a faixa não está entre as gravadas neste take.
    juce::int64 livePeakCountForTrack (int trackIndex)
    {
        auto rings = std::atomic_load (&liveRings);

        if (rings == nullptr)
            return 0;

        for (auto& r : *rings)
            if (r != nullptr && r->trackIndex == trackIndex)
                return r->totalWritten();

        return 0;
    }

    bool copyLivePeaks (int trackIndex, juce::int64 firstEntry, juce::int64 lastEntry,
                        std::vector<float>& outMin, std::vector<float>& outMax)
    {
        outMin.clear();
        outMax.clear();

        auto rings = std::atomic_load (&liveRings);

        if (rings == nullptr)
            return false;

        const LivePeakRing* ring = nullptr;

        for (auto& r : *rings)
            if (r != nullptr && r->trackIndex == trackIndex)
                ring = r.get();

        if (ring == nullptr)
            return false;

        const juce::int64 written = ring->totalWritten();
        firstEntry = juce::jmax (firstEntry, written - (juce::int64) kLivePeakCapacity);
        lastEntry = juce::jmin (lastEntry, written);

        if (lastEntry <= firstEntry)
            return true;

        const size_t count = (size_t) (lastEntry - firstEntry);
        outMin.resize (count);
        outMax.resize (count);

        for (size_t i = 0; i < count; ++i)
        {
            float mn = 0.0f, mx = 0.0f;
            ring->read (firstEntry + (juce::int64) i, mn, mx);
            outMin[i] = mn;
            outMax[i] = mx;
        }

        return true;
    }

    double livePeakSampleRate() const { return sampleRate.load(); }

    // Pico absoluto (0..1) de uma faixa do take atual, varrendo o anel de
    // picos ao vivo. Retorna false se a faixa não foi gravada neste take.
    bool peakForTrack (int trackIndex, float& peakOut)
    {
        peakOut = 0.0f;

        auto rings = std::atomic_load (&liveRings);

        if (rings == nullptr)
            return false;

        for (auto& r : *rings)
        {
            if (r == nullptr || r->trackIndex != trackIndex)
                continue;

            const juce::int64 written = r->totalWritten();
            float pk = 0.0f;

            for (juce::int64 e = 0; e < written; ++e)
            {
                float mn = 0.0f, mx = 0.0f;

                if (r->read (e, mn, mx))
                    pk = juce::jmax (pk, juce::jmax (std::abs (mn), std::abs (mx)));
            }

            peakOut = pk;
            return true;
        }

        return false;
    }

    // Limpa os anéis retidos após o stop (waveform congelada/conferência já
    // consumidos: salvou ou descartou o take).
    void clearFrozenPeaks()
    {
        std::atomic_store (&liveRings, std::shared_ptr<const std::vector<std::shared_ptr<LivePeakRing>>> ());
    }

    //==========================================================================
    // Conferência pós-gravação: estado de cada arquivo do take recém-parado.
    struct TakeFileInfo
    {
        int trackIndex = -1;
        String fileName;
        String trackName;
        int inputChannel = -1;
        bool exists = false;
        juce::int64 sizeBytes = 0;
        double durationSec = 0.0;
        int channels = 0;
        double sampleRate = 0.0;
        float peak = 0.0f;      // pico absoluto do anel ao vivo (antes do flush)
        bool hasPeak = false;
    };

    struct TakeEntry
    {
        int trackIndex = -1;
        String fileName;
        int inputChannel = -1;
        String trackName;
    };

    std::vector<TakeFileInfo> buildTakeCheck (const File& folder)
    {
        std::vector<TakeFileInfo> out;
        WavAudioFormat wav;

        for (auto& e : lastTakeEntries)
        {
            TakeFileInfo info;
            info.trackIndex = e.trackIndex;
            info.fileName = e.fileName;
            info.trackName = e.trackName;
            info.inputChannel = e.inputChannel;

            const File f = folder.getChildFile (e.fileName);
            info.exists = f.existsAsFile();
            info.sizeBytes = info.exists ? f.getSize() : 0;

            if (info.exists)
            {
                std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (new FileInputStream (f), true));

                if (reader != nullptr)
                {
                    info.channels = (int) reader->numChannels;
                    info.sampleRate = reader->sampleRate;
                    info.durationSec = reader->sampleRate > 0.0
                                         ? (double) reader->lengthInSamples / reader->sampleRate
                                         : 0.0;
                }
            }

            info.hasPeak = peakForTrack (e.trackIndex, info.peak);
            out.push_back (std::move (info));
        }

        return out;
    }

    String lastTakeReport;
    double startPosSec = 0.0;   // posição da timeline ao iniciar gravação (punch-in)
    std::vector<std::pair<String,int>> lastTakeFiles;   // (fileName, trackIndex)
    std::vector<TakeEntry> lastTakeEntries;             // idem + canal/nome (conferência)

    Result start (const File& folder, const std::vector<TrackToRecord>& tracks, bool createUniqueFilenames = false)
    {
        const double sr = sampleRate.load();
        if (sr <= 0.0)
            return Result::fail (TRANS ("Dispositivo de áudio não iniciado."));

        if (! folder.createDirectory())
            return Result::fail (TRANS ("Não foi possível criar a pasta da gravação."));

        WavAudioFormat wav;
        std::vector<std::unique_ptr<AudioFormatWriter::ThreadedWriter>> newWriters;
        std::vector<int> newInputChannels;
        std::vector<int> newTrackIndices;
        std::vector<std::shared_ptr<LivePeakRing>> newRings;   // picos ao vivo (1/faixa)

        lastTakeReport = {};
        lastTakeFiles.clear();
        lastTakeEntries.clear();
        vuAccum = 0;
        resetTelemetry();   // telemetria é por take (silêncio/dropouts começam do zero)
        lastHostTimeNs = 0;

        // Nome de faixa pode conter '/' ou ':' (quebraria o caminho) — saneia p/ montar o arquivo.
        auto sanitizeFileStem = [] (const String& s)
        {
            String out;

            for (int i = 0; i < s.length(); ++i)
            {
                if (s[i] == '/' || s[i] == '\\' || s[i] == ':')
                    out += '_';
                else
                    out += s[i];
            }

            return out;
        };

        StringArray usedFileNames;   // nomes já usados NESTE take (um não apaga o arquivo do outro)

        for (auto& t : tracks)
        {
            if (t.inputChannel < 0)
                continue;   // entrada OFF: não grava esta faixa

            String fileName;
            const String safeTrackName = sanitizeFileStem (t.trackName);

            if (createUniqueFilenames)
            {
                // nome igual ao takeFileName + número incrementado ao final
                const String base = safeTrackName.isEmpty() ? ("Faixa " + String (t.trackIndex + 1)) : safeTrackName;
                const String stem = base + "_" + String (t.inputChannel + 1).paddedLeft ('0', 2);

                // 1ª gravação: Faixa 1_01.wav ; seguintes: Faixa 1_01_2.wav, _3.wav, ...
                const String firstName = stem + ".wav";

                if (! folder.getChildFile (firstName).existsAsFile())
                {
                    fileName = firstName;
                }
                else
                {
                    int nextNum = 2;
                    while (true)
                    {
                        fileName = stem + "_" + String (nextNum) + ".wav";
                        if (! folder.getChildFile (fileName).existsAsFile())
                            break;
                        ++nextNum;
                        if (nextNum > 9999) break;
                    }
                }
            }
            else
            {
                fileName = safeTrackName + "_" + String (t.inputChannel + 1).paddedLeft ('0', 2) + ".wav";
            }

            // Duas faixas com mesmo nome+canal gerariam o mesmo arquivo: o
            // deleteFile() abaixo apagaria o WAV que a anterior acabou de criar.
            if (usedFileNames.contains (fileName))
            {
                const String stemOnly = fileName.upToLastOccurrenceOf (".wav", false, false);
                int dup = 2;

                do
                {
                    fileName = stemOnly + "_" + String (dup++) + ".wav";
                }
                while (usedFileNames.contains (fileName) && dup <= 9999);
            }

            usedFileNames.add (fileName);

            auto file = folder.getChildFile (fileName);

            if (file.existsAsFile())
                file.deleteFile();   // remove versão antiga para não sobrescrever parcialmente

            auto stream = std::make_unique<FileOutputStream> (file);

            if (stream->failedToOpen())
                return Result::fail (TRANS ("Não foi possível criar o arquivo") + " " + file.getFileName());

            // canal 17/18 (aux estéreo, inputChannel==kNumInputChannels-1) -> estéreo 2ch; outros mono 24-bit
            const int wavChannels = (t.inputChannel == kNumInputChannels - 1) ? 2 : 1;
            std::unique_ptr<AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, (unsigned int) wavChannels, 24, {}, 0));
            if (writer == nullptr)
                return Result::fail (TRANS ("Falha ao criar o escritor de WAV."));

            stream.release();
            newWriters.push_back (std::make_unique<AudioFormatWriter::ThreadedWriter> (writer.release(),
                                                                                       writerThread, 65536));
            newInputChannels.push_back (t.inputChannel);
            newTrackIndices.push_back (t.trackIndex);
            lastTakeReport += fileName + "; ";
            lastTakeFiles.push_back (std::make_pair (fileName, t.trackIndex));
            lastTakeEntries.push_back ({ t.trackIndex, fileName, t.inputChannel, t.trackName });

            // Anel de picos ao vivo da faixa (pré-alocado aqui, fora da thread de áudio).
            auto ring = std::make_shared<LivePeakRing>();
            ring->reset (t.trackIndex);
            newRings.push_back (std::move (ring));
        }

        if (newWriters.empty())
            return Result::fail (TRANS ("Nenhuma faixa armada para gravar."));

        {
            const SpinLock::ScopedLockType sl (lock);
            writers = std::move (newWriters);
            inputChannels = std::move (newInputChannels);
            trackIndices = std::move (newTrackIndices);

            liveRingPtrs.clear();

            for (auto& r : newRings)
                liveRingPtrs.push_back (r.get());

            recording = true;
        }

        // Publica os anéis p/ leitura na thread de UI (snapshot atômico).
        std::atomic_store (&liveRings,
                           std::make_shared<const std::vector<std::shared_ptr<LivePeakRing>>> (std::move (newRings)));

        return Result::ok();
    }

    void stop()
    {
        std::vector<std::unique_ptr<AudioFormatWriter::ThreadedWriter>> old;
        {
            const SpinLock::ScopedLockType sl (lock);
            recording = false;
            old = std::move (writers);
            inputChannels.clear();
            trackIndices.clear();
            writers.clear();
            liveRingPtrs.clear();
        }
        old.clear();   // destruir finaliza/flusha o cabeçalho WAV

        // Comita o bucket parcial (<256 amostras) — a thread de áudio já não
        // escreve (recording=false + writers vistos sob o mesmo lock).
        if (auto rings = std::atomic_load (&liveRings))
            for (auto& r : *rings)
                if (r != nullptr)
                    r->commit();

        // NÃO limpa os anéis aqui: eles ficam retidos p/ a waveform congelada
        // e a conferência pós-gravação. clearFrozenPeaks() limpa quando o
        // take é salvo/descartado; o próximo start() substitui o snapshot.
    }

    void audioDeviceAboutToStart (AudioIODevice* device) override
    {
        sampleRate = device->getCurrentSampleRate();
        lastHostTimeNs = 0;   // relógio do host recomeça com o dispositivo
    }

    void audioDeviceStopped() override
    {
        sampleRate = 0.0;
        if (onInputLevels) onInputLevels (std::vector<float>());
    }

    // VU METER de entrada: pico por canal físico, sempre, mesmo sem gravação.
    std::function<void (const std::vector<float>& inputPeaks)> onInputLevels;

    // VU: agrega antes de chamar (evita ~100 callbacks/s e alocação por bloco).
    int vuAccum = 0;
    static constexpr int vuEverySamples = 2048;
    std::vector<float> vuScratch;   // só thread de áudio

    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const AudioIODeviceCallbackContext& context) override
    {
        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                FloatVectorOperations::clear (outputChannelData[ch], numSamples);

        // Lacuna de callback (xrun do host/driver): compara o intervalo real
        // entre callbacks (hostTime) com o esperado por numSamples/sampleRate.
        // Só aritmética e atomic relaxado; nada de lock/alocação/IO.
        if (context.hostTimeNs != nullptr && numSamples > 0)
        {
            const juce::uint64 now = *context.hostTimeNs;

            if (lastHostTimeNs != 0 && now > lastHostTimeNs)
            {
                const double sr = sampleRate.load (std::memory_order_relaxed);
                const double expectedNs = sr > 0.0 ? (double) numSamples * 1.0e9 / sr : 0.0;
                const double deltaNs = (double) (now - lastHostTimeNs);

                if (expectedNs > 0.0 && deltaNs > expectedNs * 1.75 + 500000.0)
                {
                    // Se o relógio mudou (reset), o salto é enorme: conta como 1.
                    const double missedD = std::floor (deltaNs / expectedNs) - 1.0;
                    const juce::uint64 missed = (juce::uint64) juce::jlimit (1.0, 64.0, missedD);
                    callbackGapCount.fetch_add (missed, std::memory_order_relaxed);
                }
            }

            lastHostTimeNs = now;
        }

        // VU meter independente de gravação; pico bruto por canal físico (`abs` máximo no bloco).
        // Throttled: ~23 atualizações/s em 48 kHz, sem alocar por bloco depois do primeiro.
        if (onInputLevels && inputChannelData != nullptr && numSamples > 0)
        {
            vuAccum += numSamples;

            if (vuAccum >= vuEverySamples)
            {
                vuAccum = 0;
                vuScratch.resize ((size_t) juce::jmax (0, numInputChannels));

                for (int ch = 0; ch < numInputChannels; ++ch)
                {
                    const float* data = inputChannelData[ch];
                    float pk = 0.0f;

                    if (data != nullptr)
                        for (int i = 0; i < numSamples; ++i)
                            pk = juce::jmax (pk, std::abs (data[i]));

                    vuScratch[(size_t) ch] = pk;
                }

                onInputLevels (vuScratch);
            }
        }

        const SpinLock::ScopedTryLockType sl (lock);
        const bool wasRecording = recording.load (std::memory_order_relaxed);

        if (! sl.isLocked())
        {
            if (wasRecording)
                dropoutCount.fetch_add (1, std::memory_order_relaxed);   // bloco perdido: lock ocupado

            return;
        }

        if (! wasRecording)
            return;

        if (inputChannelData == nullptr || numSamples <= 0)
        {
            dropoutCount.fetch_add (1, std::memory_order_relaxed);   // bloco sem entrada: lacuna na gravação
            return;
        }

        const int n = jmin (numInputChannels, (int) writers.size());
        bool blockDropped = false;
        bool wroteAny = false;
        float blockPeak = 0.0f;

        auto trackPeak = [&blockPeak] (const float* data, int count)
        {
            if (data == nullptr)
                return;

            for (int i = 0; i < count; ++i)
                blockPeak = juce::jmax (blockPeak, std::abs (data[i]));
        };

        for (int w = 0; w < n; ++w)
        {
            const int inCh = inputChannels[(size_t) w];

            if (inCh < 0 || inCh >= numInputChannels)
                continue;

            if (writers[(size_t) w] == nullptr)
                continue;

            if (inCh == kNumInputChannels - 1)
            {
                // aux estéreo 17/18: grava L + R como UM canal estéreo
                if (inCh + 1 >= numInputChannels)
                    continue;
                if (inputChannelData[inCh] == nullptr || inputChannelData[inCh + 1] == nullptr)
                    continue;
                const float* stereo[2] = { inputChannelData[inCh], inputChannelData[inCh + 1] };

                if (! writers[(size_t) w]->write (stereo, numSamples))
                    blockDropped = true;

                wroteAny = true;
                trackPeak (inputChannelData[inCh], numSamples);
                trackPeak (inputChannelData[inCh + 1], numSamples);

                // Picos ao vivo (anel lock-free; sem alocação nem repaint aqui).
                if (w < (int) liveRingPtrs.size() && liveRingPtrs[(size_t) w] != nullptr)
                    liveRingPtrs[(size_t) w]->push (inputChannelData[inCh], inputChannelData[inCh + 1], numSamples);
            }
            else if (inputChannelData[inCh] != nullptr)
            {
                const float* data = inputChannelData[inCh];

                if (! writers[(size_t) w]->write (&data, numSamples))
                    blockDropped = true;

                wroteAny = true;
                trackPeak (data, numSamples);

                // Picos ao vivo (anel lock-free; sem alocação nem repaint aqui).
                if (w < (int) liveRingPtrs.size() && liveRingPtrs[(size_t) w] != nullptr)
                    liveRingPtrs[(size_t) w]->push (data, nullptr, numSamples);
            }
        }

        if (blockDropped)
            dropoutCount.fetch_add (1, std::memory_order_relaxed);   // 1 bloco perdido (qualquer faixa)

        if (wroteAny)
        {
            recSamples.fetch_add (numSamples, std::memory_order_relaxed);

            if (blockPeak < kSilencePeakThreshold)
            {
                const juce::int64 run = silentRunSamples.fetch_add (numSamples, std::memory_order_relaxed) + numSamples;
                totalSilentSamples.fetch_add (numSamples, std::memory_order_relaxed);

                if (run > longestSilentSamples.load (std::memory_order_relaxed))
                    longestSilentSamples.store (run, std::memory_order_relaxed);
            }
            else
            {
                silentRunSamples.store (0, std::memory_order_relaxed);
            }
        }
    }

private:
    TimeSliceThread writerThread { "Escrita de audio" };
    SpinLock lock;
    std::vector<std::unique_ptr<AudioFormatWriter::ThreadedWriter>> writers;
    std::vector<int> inputChannels;   // canal de entrada da mesa para cada writer
    std::vector<int> trackIndices;    // track gravada para cada writer (live waveform em todas)
    std::vector<LivePeakRing*> liveRingPtrs;   // paralelo a writers; protegido por `lock`
    // Snapshot dos anéis p/ a thread de UI (atomic_store/load shared_ptr).
    std::shared_ptr<const std::vector<std::shared_ptr<LivePeakRing>>> liveRings;
    std::atomic<bool> recording { false };
    std::atomic<double> sampleRate { 0.0 };

    // Telemetria (escrita só na thread de áudio; leitura/reset na message thread).
    std::atomic<juce::uint64> callbackGapCount { 0 };
    std::atomic<juce::uint64> dropoutCount { 0 };
    std::atomic<juce::int64> recSamples { 0 };
    std::atomic<juce::int64> silentRunSamples { 0 };
    std::atomic<juce::int64> longestSilentSamples { 0 };
    std::atomic<juce::int64> totalSilentSamples { 0 };
    juce::uint64 lastHostTimeNs = 0;   // só thread de áudio
};