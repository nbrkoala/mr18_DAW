#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "ReaperImport.h"
#include "TimelineSource.h"
#include "Project.h"
#include "MidiRender.h"
#include "MidiRouter.h"
#include "PluginScenes.h"
#include "LatencyTools.h"
#include "PinkNoise.h"
#include <map>

// Janela que mostra a interface original de um plugin.
class PluginEditorWindow : public DocumentWindow
{
public:
    PluginEditorWindow (AudioProcessorEditor* editor, const String& title,
                        std::function<void()> closed = {})
        : DocumentWindow (title, Colour (0xff323e44), DocumentWindow::closeButton),
          onClosed (std::move (closed))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        setVisible (false);

        if (onClosed)
            onClosed();   // Main salva as cadeias/estados imediatamente
    }

private:
    std::function<void()> onClosed;
};

//==============================================================================
// Toca os WAVs gravados (ch01..ch18) pelas saídas do dispositivo de áudio, uma saída por canal.
// Na MR18, cada saída USB entra no retorno USB do canal correspondente.
// Cada canal passa pela sua cadeia de plugins (VST3/AU) antes de sair.
class Player : public AudioIODeviceCallback,
               private AsyncUpdater
{
public:
    std::function<void()> onFinished;
    std::function<void (const String&)> onError;
    std::function<void()> onEditorClosed;   // salvar cadeias/estados ao fechar a janela do plugin
    std::function<void()> onPluginStateChanged;   // slot carregou/falhou/moveu: UI redesenha

    Player (Session& s, AudioPluginFormatManager& pfm) : session (s), pluginFormats (pfm)
    {
        registerAudioFormats();
        readThread.startThread();

        for (auto& w : rtaWrite)
            w.store (0, std::memory_order_relaxed);

        for (auto& p : rtaPeak)
            p.store (0.0f, std::memory_order_relaxed);

        for (auto& l : rtaLevelDb)
            l.store (-90.0f, std::memory_order_relaxed);

        for (auto& l : outLevelDb)
            l.store (-90.0f, std::memory_order_relaxed);
    }

    ~Player() override
    {
        pluginCreationAlive->store (false);   // callbacks async de criação de plugin não tocam mais neste objeto
        onFinished = nullptr;
        onError = nullptr;
        cancelPendingUpdate();
        playing = false;
        closeEditor();
        removeAllPlugins();
        unload();
        readThread.stopThread (2000);
    }

    //==========================================================================
    // Carrega os WAVs das faixas dinâmicas (nome_da_faixa_CC.wav) de uma pasta.
    // Cada faixa toca na saída escolhida no seletor "Saída".
    // Se não houver faixas, tenta o formato antigo ch01.wav ... ch18.wav.
    String load (const File& folder)
    {
        playing = false;
        clearTimeline();
        timelineMode = false;

        std::vector<TrackSource> fresh;
        double rate = 0.0;
        double firstRate = 0.0;
        bool mixedRates = false;
        int64 maxLen = 0;
        bool any = false;

        auto addFile = [&] (const File& f, int trackIndex, int outCh)
        {
            if (! f.existsAsFile())
                return;

            std::unique_ptr<AudioFormatReader> reader (audioFormats.createReaderFor (f));

            if (reader == nullptr)
                return;

            // Rates misturados tocariam na velocidade errada (readerSource não
            // reamostra): a pasta inteira é recusada em vez de tocar torto.
            if (firstRate <= 0.0)
                firstRate = reader->sampleRate;
            else if (std::abs (reader->sampleRate - firstRate) > 1.0)
                mixedRates = true;

            any = true;
            rate = reader->sampleRate;
            maxLen = jmax (maxLen, (int64) reader->lengthInSamples);

            TrackSource ts;
            ts.trackIndex = trackIndex;
            ts.outputChannel = jlimit (0, kNumChannels - 1, outCh);
            ts.reader = std::make_unique<AudioFormatReaderSource> (reader.release(), true);
            ts.buffered = std::make_unique<BufferingAudioSource> (ts.reader.get(), readThread, false, 65536, 1, false);   // sem prefill: prepareToPlay não bloqueia a UI
            ts.buffered->prepareToPlay (blockSize.load(), rate);
            fresh.push_back (std::move (ts));
        };

        // 1) Faixas dinâmicas do projeto
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            auto& def = session.trackDefs[i];

            // Saída OFF: não toca em lugar nenhum
            if (def.outputChannel == Session::TrackDef::kOutputOff)
                continue;

            // PRIMEIRO: tenta usar o takeFile já associado à faixa (gravado anteriormente)
            File f;
            if (def.takeFile.existsAsFile())
            {
                f = def.takeFile;
            }
            else
            {
                // SE fallback: tenta pelo nome padrão takeFileName na pasta atual
                const String fileName = def.takeFileName ((int) i);
                f = fileName.isEmpty() ? File() : folder.getChildFile (fileName);
            }

            if (! f.existsAsFile())
                f = def.takeFile;   // último recurso: takeFile associado

            // -1 = L/R master -> usa as duas primeiras saídas (USB 1/2)
            addFile (f, (int) i, def.outputChannel >= 0 ? def.outputChannel : 0);
        }

        // 2) Formato antigo: pasta com ch01.wav ... ch18.wav
        if (! any)
        {
            for (int ch = 0; ch < kNumChannels; ++ch)
                addFile (folder.getChildFile ("ch" + String (ch + 1).paddedLeft ('0', 2) + ".wav"), -1, ch);
        }

        if (mixedRates)
            return TRANS ("A pasta tem arquivos com sample rates diferentes; nada foi carregado. Converta tudo para o mesmo sample rate do dispositivo.");

        {
            const SpinLock::ScopedLockType sl (lock);
            sources.swap (fresh);   // as fontes antigas ficam em "fresh" e são destruídas fora do lock
            fileRate = rate;
            totalLength = maxLen;
            position = 0;
        }

        endSignalled = false;
        publishAudibility (session);

        return any ? String() : TRANS ("Nenhum arquivo de áudio encontrado nesta pasta.");
    }

    void midiClockSendSongPosition (double sec)
    {
        if (! midiClockEnabled.load()) return;
        const int midiBeats = juce::jmax (0, (int) std::floor (MidiRender::quarterBeatsAt (midiProject, juce::jmax (0.0, sec)) * 6.0 + 0.5));
        midiRouter.sendSongPositionAll (midiBeats);
    }

    void midiClockSendSongPositionCurrent()
    {
        if (! midiClockEnabled.load()) return;
        const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
        const double sec = (double) position.load() / sr;
        midiClockSendSongPosition (sec);
    }

    void midiClockSendStart()
    {
        if (! midiClockEnabled.load()) return;
        midiClockSendSongPositionCurrent();
        midiRouter.sendMidiStartAll();
    }

    void midiClockSendContinue()
    {
        if (! midiClockEnabled.load()) return;
        midiClockSendSongPositionCurrent();
        midiRouter.sendMidiContinueAll();
    }

    void midiClockSendStop()
    {
        if (! midiClockEnabled.load()) return;
        midiRouter.sendMidiStopAll();
    }

    String play()
    {
        if (timelineMode.load())
        {
            const double len = getLengthSeconds();

            if (len <= 0.0)
                return TRANS ("Nenhum projeto carregado. Abra um projeto Reaper ou uma gravação.");

            if (getPositionSeconds() >= len - 0.001)
                seekSeconds (0.0);

            endSignalled = false;
            playing = true;
            midiClockSendStart();
            return {};
        }

        if (totalLength.load() <= 0)
            return TRANS ("Nenhuma gravação carregada. Grave algo ou use Abrir gravação.");

        const double sr = sampleRate.load();

        if (sr > 0.0 && std::abs (fileRate - sr) > 1.0)
            return TRANS ("A gravação tem um sample rate diferente do dispositivo. Ajuste na guia Configurações.")
                     + " (" + String (fileRate, 0) + " / " + String (sr, 0) + " Hz)";

        if (position.load() >= totalLength.load())
            seekSeconds (0.0);

        playing = true;
        midiClockSendStart();
        return {};
    }

    void pause()
    {
        playing = false;
        midiClockSendStop();
        midiRouter.panic();   // note-off/all-off + pending cancel em pause/stop/seek/project changes
    }

    // resume playing WITHOUT re-seeking / no `if(getPositionSeconds()>=len...seekSeconds(0))`. keeps current position.
    // Devolve erro se o rate da gravação não bate com o dispositivo (tocaria na
    // velocidade errada em silêncio): o chamador mostra a mensagem e não retoma.
    String resumeNoSeek()
    {
        if (! timelineMode.load())
        {
            const double sr = sampleRate.load();

            if (sr > 0.0 && std::abs (fileRate - sr) > 1.0)
                return TRANS ("A gravação tem um sample rate diferente do dispositivo. Ajuste na guia Configurações.")
                         + " (" + String (fileRate, 0) + " / " + String (sr, 0) + " Hz)";
        }

        endSignalled = false;
        playing = true;
        midiClockSendContinue();
        return {};
    }

    // Descarta o áudio carregado (ex.: gravação temporária apagada).
    void clearLoadedAudio()
    {
        playing = false;
        unload();
    }

    void stop()
    {
        playing = false;
        midiClockSendStop();
        midiRouter.panic();
        seekSeconds (0.0);   // seek também chama panic; sem notas presas
    }

    void seekSeconds (double seconds)
    {
        endSignalled = false;
        midiClockSendStop();   // seek flush; song position enviado com start/continue conforme transport
        midiRouter.panic();   // seek não deixa notes-on nem eventos pendentes órfãos
        const SpinLock::ScopedLockType sl (lock);

        if (timelineMode.load() && timelineBuffered != nullptr)
        {
            const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
            const int64 total = timelineBuffered->getTotalLength();
            // marcador vermelho livre em qualquer ponto; NÃO limitar ao final da última track
            const int64 p = juce::jmax<int64> (0, (int64) (seconds * sr));   // sem upper-bound `total`
            timelineBuffered->setNextReadPosition (p);
            position = p;
            midiClockSendSongPosition (juce::jmax (0.0, seconds));   // seek Song Position
            (void) total;
            return;
        }

        const int64 p = juce::jmax<int64> (0, (int64) (seconds * jmax (1.0, fileRate)));   // sem upper-bound
        position = p;
        midiClockSendSongPosition (juce::jmax (0.0, seconds));   // seek Song Position

        for (auto& src : sources)
            if (src.buffered != nullptr)
                src.buffered->setNextReadPosition (p);
    }

    bool isPlaying() const          { return playing.load(); }

    MidiRouter& getMidiRouter() { return midiRouter; }
    void panicMidi() { midiRouter.panic(); }
    void setMidiClockEnabled (bool enabled) { midiClockEnabled = enabled; }
    bool isMidiClockEnabled() const { return midiClockEnabled.load(); }

    void renderMidiBlock (double startSec, double endSec, int numSamples, double sr)
    {
        if (numSamples <= 0 || sr <= 0.0 || endSec <= startSec)
            return;

        std::map<std::string, MidiBuffer> outputs;

        for (size_t track = 0; track < midiProject.tracks.size(); ++track)
        {
            const auto& tr = midiProject.tracks[track];
            if (! tr.isMidi || tr.muted)
                continue;

            const juce::String outputId = tr.midiOutputId;
            if (outputId.isEmpty())
                continue;

            // `midiOutput` legado não é usado no roteamento por identifier.
            // `midiChannel` vem por faixa; event.channel é remapeado.
            auto evs = MidiRender::renderMidiRangeForTrack (midiProject, (int) track,
                                                            startSec, endSec, sr, numSamples, true);

            if (evs.empty())
                continue;

            auto& buf = outputs[outputId.toStdString()];

            for (const auto& ev : evs)
                buf.addEvent (ev.message, ev.samplePos);
        }

        for (auto& kv : outputs)
        {
            auto outputId = juce::String::fromUTF8 (kv.first.c_str());
            midiRouter.sendBlock (outputId, kv.second, sr);
        }
    }

    void renderMidiClockBlock (double startSec, double endSec, int numSamples, double sr)
    {
        if (! midiClockEnabled.load() || numSamples <= 0 || sr <= 0.0 || endSec <= startSec)
            return;

        std::map<std::string, MidiBuffer> outputs;

        // Clock vai para outputs MIDI da faixa; independente de notas/CC neste bloco.
        for (const auto& tr : midiProject.tracks)
            if (tr.isMidi && tr.midiOutputId.isNotEmpty())
                outputs[tr.midiOutputId.toStdString()];   // cria buffer vazio

        if (outputs.empty())
            return;

        auto evs = MidiRender::renderMidiClockRange (midiProject, startSec, endSec, sr, numSamples);

        // `renderMidiClockRange` é global; enviar para todos os outputs MIDI.
        for (auto& kv : outputs)
        {
            // Precisa reconstruir `MidiBuffer` por output, pois `MidiBuffer::addEvent`
            // recebe referência e eventos internos são copiados. `evs` é compartilhado.
            for (const auto& ev : evs)
                kv.second.addEvent (ev.message, ev.samplePos);
        }

        for (auto& kv : outputs)
            if (! kv.second.isEmpty())
                midiRouter.sendBlock (juce::String::fromUTF8 (kv.first.c_str()), kv.second, sr);
    }

    // Processar plugins ao tocar gravação (gravação em si continua crua; exportar pergunta à parte).
    bool getProcessPluginsOnPlayback() const { return processPluginsOnPlayback.load(); }
    void setProcessPluginsOnPlayback (bool shouldProcess) { processPluginsOnPlayback = shouldProcess; }

    // Publica snapshot de mute/solo p/ a thread de áudio (chamar na thread de
    // mensagens quando session.trackDefs/canais mudam). Sem esta cópia, o
    // callback lia o vetor da Session sem sincronização (UAF ao editar faixas
    // durante a reprodução). Early-out quando nada mudou.
    void publishAudibility (Session& s)
    {
        auto current = std::atomic_load (&audibility);

        if (current != nullptr && current->trackMuted.size() == s.trackDefs.size())
        {
            bool same = true;

            for (size_t i = 0; i < s.trackDefs.size() && same; ++i)
                same = current->trackMuted[i] == (s.trackDefs[i].muted ? 1 : 0)
                    && current->trackSolo[i] == (s.trackDefs[i].solo ? 1 : 0);

            for (int i = 0; i < kNumChannels && same; ++i)
                same = current->channelMuted[(size_t) i] == (s[i].muted ? 1 : 0)
                    && current->channelSolo[(size_t) i] == (s[i].solo ? 1 : 0);

            if (same)
                return;
        }

        auto snap = std::make_shared<AudibilitySnapshot> ();
        snap->trackMuted.resize (s.trackDefs.size());
        snap->trackSolo.resize (s.trackDefs.size());

        for (size_t i = 0; i < s.trackDefs.size(); ++i)
        {
            snap->trackMuted[i] = s.trackDefs[i].muted ? 1 : 0;
            snap->trackSolo[i] = s.trackDefs[i].solo ? 1 : 0;
            snap->anyTrackSolo = snap->anyTrackSolo || s.trackDefs[i].solo;
        }

        for (int i = 0; i < kNumChannels; ++i)
        {
            snap->channelMuted[(size_t) i] = s[i].muted ? 1 : 0;
            snap->channelSolo[(size_t) i] = s[i].solo ? 1 : 0;
            snap->anyChannelSolo = snap->anyChannelSolo || s[i].solo;
        }

        std::atomic_store (&audibility, std::shared_ptr<const AudibilitySnapshot> (std::move (snap)));
    }

    // Latência por canal: soma AudioProcessor::getLatencySamples() (não compensa!). 
    int chainLatencySamples (int ch) const
    {
        int total = 0;
        const juce::SpinLock::ScopedLockType sl (lock);
        if (ch < 0 || ch >= kNumChannels) return 0;
        for (auto& sp : chains[(size_t) ch])
            if (sp->instance != nullptr && ! sp->bypass && ! bypassAll.load())
                total += sp->instance->getLatencySamples();
        return total;
    }

    // Mesma latência em milissegundos (0 se o áudio ainda não iniciou) e tamanho do buffer em ms.
    double chainLatencyMs (int ch) const
    {
        const double sr = sampleRate.load();
        return sr > 0.0 ? 1000.0 * (double) chainLatencySamples (ch) / sr : 0.0;
    }

    double bufferMs() const
    {
        const double sr = sampleRate.load();
        return sr > 0.0 ? 1000.0 * (double) blockSize.load() / sr : 0.0;
    }

    // Pior latência de cadeia entre TODOS os canais: os canais correm em
    // paralelo, então o caminho crítico é o máximo (nunca a soma).
    // channelOut (opcional) recebe o canal 0-based detentor do máximo (-1 = nenhum).
    int worstChainLatencySamples (int* channelOut = nullptr) const
    {
        int worst = 0, worstCh = -1;
        const juce::SpinLock::ScopedLockType sl (lock);

        if (! bypassAll.load())
        {
            for (int ch = 0; ch < kNumChannels; ++ch)
            {
                int total = 0;

                for (auto& sp : chains[(size_t) ch])
                    if (sp->instance != nullptr && ! sp->bypass)
                        total += juce::jmax (0, sp->instance->getLatencySamples());

                if (total > worst)
                {
                    worst = total;
                    worstCh = ch;
                }
            }
        }

        if (channelOut != nullptr)
            *channelOut = worstCh;

        return worst;
    }

    // Latência declarada de UM slot (0 se vazio/carregando/bypass/bypass geral). (ms)
    double pluginLatencyMs (int ch, int slot) const
    {
        const double sr = sampleRate.load();
        if (sr <= 0.0 || ch < 0 || ch >= kNumChannels)
            return 0.0;

        const juce::SpinLock::ScopedLockType sl (lock);

        if (slot < 0 || slot >= (int) chains[(size_t) ch].size() || bypassAll.load())
            return 0.0;

        const auto& sp = chains[(size_t) ch][(size_t) slot];

        if (sp == nullptr || sp->instance == nullptr || sp->bypass)
            return 0.0;

        return 1000.0 * (double) juce::jmax (0, sp->instance->getLatencySamples()) / sr;
    }

    // Quantos slots de plugin estão carregados (instância pronta) no canal.
    int chainPluginCount (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels)
            return 0;

        const juce::SpinLock::ScopedLockType sl (lock);
        int count = 0;

        for (auto& sp : chains[(size_t) ch])
            if (sp != nullptr && sp->instance != nullptr)
                ++count;

        return count;
    }

    // O canal tem ao menos um plugin carregado? (loopback "com plugins")
    bool hasChainPlugins (int ch) const
    {
        return chainPluginCount (ch) > 0;
    }

    // --- Teste de latência por loopback (Fase 2) -----------------------------
    // A thread de mensagens prepara o pedido (startLoopbackProbe); a thread de
    // áudio captura a entrada escolhida e injeta o sinal na saída escolhida,
    // sem alocar nem bloquear. A UI faz polling em pollLoopbackCapture().
    //   0 = Idle, 1 = Requested, 2 = Running, 3 = Done
    // chainChannel: -1 = probe direto na saída crua (mede só o interface).
    //               >= 0 = probe injetado ANTES da cadeia de plugins daquele
    //               canal, atravessando os plugins antes de sair (mede a
    //               latência real com processamento). O probe sai na saída do
    //               próprio canal da cadeia (mapeamento 1:1 do loop ao vivo).
    bool startLoopbackProbe (int outputChannel, int inputChannel, int chainChannel = -1)
    {
        if (loopbackState.load (std::memory_order_acquire) != 0)
            return false;

        // Os índices são canais do DISPOSITIVO DE ÁUDIO (o diálogo os popula de
        // getOutputChannelNames/getInputChannelNames), não a contagem interna do
        // app. A injeção/captura já limitam pela contagem real do callback
        // (numOutputChannels/numInputChannels), então aqui só rejeita índice
        // negativo. (Antes limitava a kNumChannels=18 e recusava em silêncio
        // interfaces com mais canais.)
        if (outputChannel < 0 || inputChannel < 0)
            return false;

        if (loopbackSignal.empty() || loopbackCapture.empty())
            return false;

        loopbackOutCh.store (outputChannel, std::memory_order_relaxed);
        loopbackInCh.store (inputChannel, std::memory_order_relaxed);
        loopbackChainCh.store (chainChannel, std::memory_order_relaxed);
        loopbackInputPeak.store (0.0f, std::memory_order_relaxed);
        loopbackPos = 0;
        loopbackState.store (1, std::memory_order_release);
        return true;
    }

    bool pollLoopbackCapture (std::vector<float>& dest)
    {
        if (loopbackState.load (std::memory_order_acquire) != 3)
            return false;

        dest.assign (loopbackCapture.begin(), loopbackCapture.end());
        loopbackState.store (0, std::memory_order_release);
        return true;
    }

    void cancelLoopbackProbe()
    {
        // Descarta também um resultado já pronto (estado 3): sem isso, um
        // timeout/cancelamento que corre com o fim da captura deixava o estado
        // preso e o próximo teste falhava em startLoopbackProbe().
        loopbackState.store (0, std::memory_order_release);
    }

    int getLoopbackMaxLagSamples() const { return loopbackMaxLagSamples.load (std::memory_order_relaxed); }

    // Pico (0..1) do sinal capturado na entrada durante o teste de loopback
    // (máximo acumulado desde o início do teste). A UI lê na thread de mensagens
    // pra mostrar um medidor de retorno.
    float getLoopbackInputLevel() const { return loopbackInputPeak.load (std::memory_order_relaxed); }

    std::vector<float> getLoopbackProbeSignal() const { return LatencyTools::Loopback::makeProbeSignal(); }

    // Processa um buffer offline pela cadeia do canal (stems com plugins).
    // Cada canal do buffer passa pela cadeia como mono (mesma soma do
    // processChain). Seguro de chamar quando bypassAll está ligado: a thread
    // de áudio então não chama processBlock em nenhum plugin, e aqui só se
    // copia os ponteiros sob trava — o processamento roda com buffers locais.
    void processBufferOffline (int ch, juce::AudioBuffer<float>& buffer)
    {
        if (! isPositiveAndBelow (ch, kNumChannels) || buffer.getNumSamples() <= 0)
            return;

        struct Entry { AudioPluginInstance* inst = nullptr; bool bypass = false; };
        std::vector<Entry> entries;

        {
            const SpinLock::ScopedLockType sl (lock);

            for (auto& sp : chains[(size_t) ch])
                if (sp->instance != nullptr)
                    entries.push_back ({ sp->instance.get(), sp->bypass });
        }

        if (entries.empty())
            return;

        juce::ScopedNoDenormals noDenormals;

        constexpr int block = 1024;
        juce::AudioBuffer<float> work (8, block);
        juce::AudioBuffer<float> mono (1, block);
        juce::MidiBuffer localMidi;

        for (int chan = 0; chan < buffer.getNumChannels(); ++chan)
        {
            const int total = buffer.getNumSamples();

            for (int pos = 0; pos < total; pos += block)
            {
                const int n = jmin (block, total - pos);
                mono.copyFrom (0, 0, buffer, chan, pos, n);

                for (auto& e : entries)
                {
                    if (e.bypass)
                        continue;

                    const int nIn = e.inst->getTotalNumInputChannels();
                    const int nOut = e.inst->getTotalNumOutputChannels();
                    const int nCh = jlimit (1, 8, jmax (nIn, nOut));

                    for (int c = 0; c < nCh; ++c)
                        work.copyFrom (c, 0, mono, 0, 0, n);

                    juce::AudioBuffer<float> view (work.getArrayOfWritePointers(), nCh, n);
                    localMidi.clear();
                    e.inst->processBlock (view, localMidi);

                    const int outUsed = jlimit (1, nCh, nOut);
                    auto* dst = mono.getWritePointer (0);
                    FloatVectorOperations::clear (dst, n);

                    for (int c = 0; c < outUsed; ++c)
                        FloatVectorOperations::add (dst, view.getReadPointer (c), n);

                    if (outUsed > 1)
                        FloatVectorOperations::multiply (dst, 1.0f / (float) outUsed, n);
                }

                buffer.copyFrom (chan, pos, mono, 0, 0, n);
            }
        }
    }

    // Presets por plugin (estado interno em base64) — `ROTEIRO`, não por música; não testado.
    bool savePluginPreset (int ch, int index, const File& file)
    {
        // getStateInformation roda SOB a trava: sem ela, a thread de áudio pode
        // estar dentro de processBlock da mesma instância (corrida no plugin).
        // As cadeias só mudam na thread da interface, a mesma daqui.
        Slot* slot = nullptr;

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            if (ch < 0 || ch >= kNumChannels) return false;
            if (index < 0 || index >= (int) chains[(size_t) ch].size()) return false;
            slot = chains[(size_t) ch][(size_t) index].get();
        }

        juce::MemoryBlock state;
        String instName;

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            auto* inst = slot->instance.get();
            if (inst == nullptr) return false;
            instName = inst->getName();
            inst->getStateInformation (state);
        }

        slot->lastState = state;

        juce::XmlElement x ("preset");
        x.setAttribute ("name", instName);
        x.setAttribute ("state", state.toBase64Encoding());
        return x.writeTo (file);
    }

    bool loadPluginPreset (int ch, int index, const File& file)
    {
        // set/getStateInformation rodam SOB a trava (nunca em paralelo com o
        // processBlock da mesma instância na thread de áudio).
        Slot* slot = nullptr;

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            if (ch < 0 || ch >= kNumChannels) return false;
            if (index < 0 || index >= (int) chains[(size_t) ch].size()) return false;
            slot = chains[(size_t) ch][(size_t) index].get();
        }

        auto xml = juce::parseXML (file);
        if (xml == nullptr) return false;

        const juce::String b64 = xml->getStringAttribute ("state");
        juce::MemoryBlock state;
        if (b64.isNotEmpty()) state.fromBase64Encoding (b64);

        juce::MemoryBlock currentState;

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            auto* inst = slot->instance.get();
            if (inst == nullptr) return false;
            inst->setStateInformation (state.getData(), (int) state.getSize());
            inst->getStateInformation (currentState);
        }

        slot->lastState = currentState.isEmpty() ? state : currentState;
        return true;
    }

    //==========================================================================
    // Cenas de plugins: snapshot dos estados (parâmetros + bypass) dos plugins
    // já carregados. Aplicar uma cena NUNCA carrega/descarrega plugin — só reaplica
    // o estado nos slots que continuam com o mesmo plugin, então é instantâneo.
    //
    // Captura o estado ATUAL de todos os plugins prontos. Retorna false se não
    // há nenhum plugin carregado para capturar.
    bool capturePluginScene (std::vector<PluginSceneStep>& out) const
    {
        out.clear();

        struct Item { int channel; int slot; Slot* slotPtr; };
        std::vector<Item> items;

        {
            const SpinLock::ScopedLockType sl (lock);

            for (int ch = 0; ch < kNumChannels; ++ch)
            {
                auto& chain = chains[(size_t) ch];

                for (int i = 0; i < (int) chain.size(); ++i)
                {
                    auto* s = chain[(size_t) i].get();

                    if (s != nullptr && s->instance != nullptr && s->state == PluginSlotState::Ready)
                        items.push_back ({ ch, i, s });
                }
            }
        }

        for (auto& it : items)
        {
            PluginSceneStep step;
            step.channel = it.channel;
            step.slot = it.slot;

            {
                const SpinLock::ScopedLockType sl (lock);

                if (it.slotPtr->instance == nullptr || it.slotPtr->state != PluginSlotState::Ready)
                    continue;   // mudou entre a coleta e a leitura: ignora

                step.pluginName = it.slotPtr->desc.name;
                step.bypass = it.slotPtr->bypass;
                it.slotPtr->instance->getStateInformation (step.state);

                if (! step.state.isEmpty())
                    it.slotPtr->lastState = step.state;
            }

            out.push_back (std::move (step));
        }

        return ! out.empty();
    }

    struct PluginSceneApplyResult
    {
        int applied = 0;
        int skipped = 0;   // slot vazio, plugin diferente ou ainda carregando
    };

    // Reaplica uma cena capturada: estado + bypass por slot. Slot vazio, plugin
    // trocado (desc.name diferente) ou carregando é ignorado e contado em skipped.
    PluginSceneApplyResult applyPluginScene (const std::vector<PluginSceneStep>& steps)
    {
        PluginSceneApplyResult result;

        for (const auto& step : steps)
        {
            if (! isPositiveAndBelow (step.channel, kNumChannels))
            {
                ++result.skipped;
                continue;
            }

            bool ok = false;

            {
                const SpinLock::ScopedLockType sl (lock);
                auto& chain = chains[(size_t) step.channel];

                if (isPositiveAndBelow (step.slot, (int) chain.size()))
                {
                    auto* s = chain[(size_t) step.slot].get();

                    if (s != nullptr && s->instance != nullptr && s->state == PluginSlotState::Ready
                        && s->desc.name.equalsIgnoreCase (step.pluginName))
                    {
                        s->instance->setStateInformation (step.state.getData(), (int) step.state.getSize());
                        s->bypass = step.bypass;

                        MemoryBlock currentState;
                        s->instance->getStateInformation (currentState);
                        s->lastState = currentState.isEmpty() ? step.state : currentState;
                        ok = true;
                    }
                }
            }

            if (ok) ++result.applied;
            else    ++result.skipped;
        }

        return result;
    }

    // Bypass geral de plugins (Pânico).
    bool getBypassAll() const { return bypassAll.load(); }
    void setBypassAll (bool shouldBypass) { bypassAll = shouldBypass; }
    bool hasTake() const
    {
        if (timelineMode.load())
            return getLengthSeconds() > 0.0;

        return totalLength.load() > 0;
    }

    double getLengthSeconds() const
    {
        if (timelineMode.load())
            return timelineLengthSeconds.load();

        return fileRate > 0.0 ? (double) totalLength.load() / fileRate : 0.0;
    }

    double getPositionSeconds() const
    {
        if (timelineMode.load())
        {
            // TryLock: o timer de UI nunca espinha esperando o bloco de áudio
            // (nem rouba o lock dele, o que silenciaria o bloco). Sem trava ou
            // sem comprimento, devolve a última posição lida.
            const SpinLock::ScopedTryLockType sl (lock);

            if (! sl.isLocked())
                return lastTimelinePosSec.load();

            if (timelineBuffered == nullptr || timelineBuffered->getTotalLength() <= 0)
                return lastTimelinePosSec.load();

            const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
            const double posSec = (double) timelineBuffered->getNextReadPosition() / sr;
            lastTimelinePosSec = posSec;
            return posSec;
        }

        return fileRate > 0.0 ? (double) position.load() / fileRate : 0.0;
    }

    // Retorna o Gain Reduction do compressor para um canal (em dB, 0 = sem compressão)
    float getCompGR (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels) return 0.0f;
        return compGR[(size_t) ch];
    }

    double getSampleRate() const { return sampleRate.load(); }

    // Copia as últimas `n` amostras de entrada crua (PRE-EQ) do canal para o RTA.
    void copyRtaSamples (int ch, float* dest, int n) const
    {
        if (dest == nullptr || n <= 0 || ch < 0 || ch >= kNumChannels)
            return;

        const int mask = kRtaSize - 1;
        const int w = rtaWrite[(size_t) ch].load (std::memory_order_relaxed);

        for (int i = 0; i < n; ++i)
            dest[i] = rtaRing[(size_t) ch][(size_t) ((w - n + i) & mask)];
    }

    // Copia as últimas `n` amostras da referência enviada (ruído rosa
    // efetivamente injetado na saída pelo Player). Ring buffer lock-free: a
    // audio thread só escreve; a message thread só lê.
    void copyPinkNoiseReferenceSamples (float* dest, int n) const
    {
        if (dest == nullptr || n <= 0)
            return;

        const int mask = kRefSize - 1;
        const int w = refWrite.load (std::memory_order_acquire);

        for (int i = 0; i < n; ++i)
            dest[i] = refRing[(size_t) ((w - n + i) & mask)];
    }

    float getInputPeak (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels) return 0.0f;
        return rtaPeak[(size_t) ch].load (std::memory_order_relaxed);
    }

    // Nivel de entrada em dBFS (RMS com ataque/release) do canal.
    float getInputLevelDb (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels) return -90.0f;
        return rtaLevelDb[(size_t) ch].load (std::memory_order_relaxed);
    }

    // Nivel de SAÍDA USB em dBFS (o que o app envia à mesa), mesma suavização.
    // É o que faz o VU do Mixer acompanhar o Click/guia/VS gerados pelo app.
    float getOutputLevelDb (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels) return -90.0f;
        return outLevelDb[(size_t) ch].load (std::memory_order_relaxed);
    }

    // ---- Master do DAW: medidor/LUFS/mono (atomics lidos pela UI a 30 Hz) ----
    void setMasterMeterEnabled (bool on)
    {
        masterMeterEnabled.store (on, std::memory_order_relaxed);

        if (! on)
        {
            for (auto& v : masterPeakDb)  v.store (-90.0f, std::memory_order_relaxed);
            for (auto& v : masterLevelDb) v.store (-90.0f, std::memory_order_relaxed);
            masterLufs.store (-70.0f, std::memory_order_relaxed);
        }
    }

    bool isMasterMeterEnabled() const { return masterMeterEnabled.load (std::memory_order_relaxed); }

    void setMasterMono (bool on) { masterMono.store (on, std::memory_order_relaxed); }
    bool isMasterMono() const { return masterMono.load (std::memory_order_relaxed); }

    float getMasterPeakDb (int ch) const
    {
        return masterPeakDb[(size_t) juce::jlimit (0, 1, ch)].load (std::memory_order_relaxed);
    }

    float getMasterLevelDb (int ch) const
    {
        return masterLevelDb[(size_t) juce::jlimit (0, 1, ch)].load (std::memory_order_relaxed);
    }

    float getMasterLufs() const { return masterLufs.load (std::memory_order_relaxed); }

    // Importa `.rpp` (Reaper/SWS) e já prepara o playback da timeline completa.
    Project::Data loadReaper (const File& rpp)
    {
        auto proj = ReaperImport::parse (rpp);

        if (! proj.tracks.empty() || ! proj.clips.empty())
            loadProject (proj);

        return proj;
    }

    // Carrega um projeto (`.rpp` importado ou `.mr18` aberto) na timeline.
    void loadProject (const Project::Data& project)
    {
        playing = false;
        midiRouter.panic();
        midiProject = project;

        // O clique acompanha o projeto: se ele cresceu (gravação/edição), estende a duração.
        if (metronomeLengthSec < project.lengthSeconds())
            metronomeLengthSec = project.lengthSeconds();

        auto source = std::make_unique<TimelineSource> (project, audioFormats);
        auto buffered = std::make_unique<BufferingAudioSource> (source.get(), readThread, false,
                                                                65536, kNumChannels, false);   // sem prefill: não bloqueia a UI

        const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
        const int bs = blockSize.load();

        const double timelineLen = juce::jmax (project.lengthSeconds(), metronomeLengthSec);

        source->prepareToPlay (bs, sr);
        source->setClick (clickEnabled.load(), clickVolumeDb.load(), clickOutput.load());
        source->setMetronomeLength (metronomeLengthSec);
        source->setProjectLengthOverride (timelineLen);
        source->setClickSound (metronomeSoundFile);
        buffered->prepareToPlay (bs, sr);
        buffered->setNextReadPosition (0);

        // Troca sob a trava; a destruição das fontes antigas fica FORA dela
        // (o destrutor do BufferingAudioSource espera o chunk em voo na thread
        // de leitura — segurando a trava, travaria a thread de áudio junto).
        std::unique_ptr<TimelineSource> oldSource;
        std::unique_ptr<BufferingAudioSource> oldBuffered;
        std::vector<TrackSource> oldSources;

        {
            const SpinLock::ScopedLockType sl (lock);

            oldSource = std::move (timelineSource);
            oldBuffered = std::move (timelineBuffered);
            oldSources = std::move (sources);

            timelineSource = std::move (source);
            timelineBuffered = std::move (buffered);
            timelineLengthSeconds = timelineLen;
            timelineMode = true;
            totalLength = 0;
            position = 0;
        }

        endSignalled = false;
        publishAudibility (session);
        // oldBuffered/oldSource/oldSources destruídos aqui, fora da trava
        // (ordem reversa: buffered antes da fonte, como deve ser).
    }

    // Atualiza mute/solo/volume/pan/saída sem reabrir os arquivos.
    void updateTimelineTracks (const std::vector<Project::Track>& tracks)
    {
        bool midiPanic = false;

        for (size_t i = 0; i < tracks.size(); ++i)
        {
            const auto& nt = tracks[i];
            if (! nt.isMidi)
                continue;

            if (i < midiProject.tracks.size())
            {
                const auto& ot = midiProject.tracks[i];
                if (ot.muted != nt.muted || ot.solo != nt.solo
                    || ot.midiOutputId != nt.midiOutputId || ot.midiChannel != nt.midiChannel)
                    midiPanic = true;
            }
        }

        if (timelineSource != nullptr)
            timelineSource->updateTrackStates (tracks);

        midiProject.tracks = tracks;
        if (midiPanic) midiRouter.panic();
    }

    void setTimelineLoop (bool enabled, double startSec, double endSec)
    {
        timelineLoop = enabled;
        timelineLoopStartSec = juce::jmax (0.0, startSec);
        timelineLoopEndSec = juce::jmax (startSec, endSec);
    }

    void setTimelineClick (bool enabled, double volumeDb, int outputChannel)
    {
        clickEnabled = enabled;
        clickVolumeDb = volumeDb;
        clickOutput = juce::jlimit (-2, kNumChannels - 1, outputChannel);   // -2 = sem saída (off)

        if (timelineSource != nullptr)
            timelineSource->setClick (enabled, volumeDb, clickOutput.load());
    }

    // Som do metrônomo: WAV customizado carregado em memória (vazio = sintetizado).
    void setMetronomeSound (const juce::String& path)
    {
        metronomeSoundFile = juce::File (path);

        if (timelineSource != nullptr)
            timelineSource->setClickSound (metronomeSoundFile);
    }

    // Duração do clique (M-/M+), sem clipe/arquivo na timeline.
    void setMetronomeLength (double sec)
    {
        metronomeLengthSec = juce::jmax (0.1, sec);

        if (timelineSource != nullptr)
            timelineSource->setMetronomeLength (metronomeLengthSec);
    }

    // Piso do comprimento da timeline (permite Play em projeto vazio).
    void setTimelineLength (double sec)
    {
        const double len = juce::jmax (0.0, sec);
        timelineLengthSeconds = len;

        if (timelineSource != nullptr)
            timelineSource->setProjectLengthOverride (len);
    }

    // BPM global do projeto (grade + clique).
    void setProjectTempo (double bpm)
    {
        if (timelineSource != nullptr)
            timelineSource->setProjectTempo (bpm);
    }

    // Mapa de tempo completo (nós de mudança de BPM).
    void setTempoMap (const std::vector<Project::TempoPoint>& map)
    {
        if (timelineSource != nullptr)
            timelineSource->setTempoMap (map);
    }

    bool isTimelineMode() const { return timelineMode.load(); }

    //==========================================================================
    // Plugins: cada canal tem uma lista (cadeia). O plugin é carregado em segundo plano.
    static constexpr int kMaxPluginsPerChannel = 5;   // limite 5 plugins por canal

    // Carregamento assíncrono de cada slot: a instância só fica "pronta"
    // depois de criada, preparada e com o estado aplicado.
    enum class PluginSlotState { Loading, Ready, Failed };

    bool addPlugin (int ch, const PluginDescription& desc, const MemoryBlock& stateToApply = MemoryBlock(), bool bypass = false)
    {
        if (! isPositiveAndBelow (ch, kNumChannels))
            return false;

        const int id = nextId++;

        {
            const SpinLock::ScopedLockType sl (lock);
            if ((int) chains[(size_t) ch].size() >= kMaxPluginsPerChannel)
                return false;   // máximo 5 plugins por canal

            auto slot = std::make_unique<Slot> (id, desc, stateToApply);
            slot->bypass = bypass;   // estado começa em Loading (construtor do Slot)
            chains[(size_t) ch].push_back (std::move (slot));
        }

        if (onPluginStateChanged)
            onPluginStateChanged();

        const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;

        pluginFormats.createPluginInstanceAsync (desc, sr, blockSize.load(),
            [this, alive = pluginCreationAlive, ch, id, stateToApply] (std::unique_ptr<AudioPluginInstance> instance, const String& error)
            {
                if (! alive->load (std::memory_order_relaxed))
                    return;   // Player destruído antes da entrega: não tocar em `this`
                if (instance == nullptr)
                {
                    {
                        const SpinLock::ScopedLockType sl (lock);

                        for (auto& s : chains[(size_t) ch])
                            if (s->id == id)
                            {
                                s->state = PluginSlotState::Failed;
                                s->loadError = error;
                                break;
                            }
                    }

                    if (onPluginStateChanged)
                        onPluginStateChanged();

                    if (onError)
                        onError (TRANS ("Não foi possível carregar o plugin") + ": " + error);

                    return;
                }

                preparePlugin (*instance);

                // Restaura estado interno do plugin (ajustes) depois do carregamento assíncrono.
                if (! stateToApply.isEmpty())
                    instance->setStateInformation (stateToApply.getData(), (int) stateToApply.getSize());

                MemoryBlock currentState;
                instance->getStateInformation (currentState);

                bool becameReady = false;

                {
                    const SpinLock::ScopedLockType sl (lock);

                    for (auto& s : chains[(size_t) ch])
                        if (s->id == id)
                        {
                            s->lastState = currentState.isEmpty() ? stateToApply : currentState;
                            s->instance = std::move (instance);
                            s->state = PluginSlotState::Ready;
                            becameReady = true;
                            break;
                        }
                }

                if (becameReady && onPluginStateChanged)
                    onPluginStateChanged();
            });

        return true;
    }

    // Estado de carregamento de um slot (UI: "Carregando..."/"Pronto"/erro).
    PluginSlotState pluginSlotState (int ch, int slot) const
    {
        const SpinLock::ScopedLockType sl (lock);

        if (! isPositiveAndBelow (ch, kNumChannels))
            return PluginSlotState::Failed;

        auto& chain = chains[(size_t) ch];

        if (! isPositiveAndBelow (slot, (int) chain.size()))
            return PluginSlotState::Failed;

        return chain[(size_t) slot]->state;
    }

    bool isPluginReady (int ch, int slot) const
    {
        return pluginSlotState (ch, slot) == PluginSlotState::Ready;
    }

    String pluginLoadError (int ch, int slot) const
    {
        const SpinLock::ScopedLockType sl (lock);

        if (! isPositiveAndBelow (ch, kNumChannels))
            return {};

        auto& chain = chains[(size_t) ch];

        if (! isPositiveAndBelow (slot, (int) chain.size()))
            return {};

        return chain[(size_t) slot]->loadError;
    }

    // Bypass individual: mantém instância/estado; só para de processar este plugin.
    void setPluginBypass (int ch, int slot, bool shouldBypass)
    {
        const SpinLock::ScopedLockType sl (lock);

        if (! isPositiveAndBelow (ch, kNumChannels))
            return;

        auto& chain = chains[(size_t) ch];

        if (! isPositiveAndBelow (slot, (int) chain.size()))
            return;

        chain[(size_t) slot]->bypass = shouldBypass;
    }

    bool getPluginBypass (int ch, int slot) const
    {
        const SpinLock::ScopedLockType sl (lock);

        if (! isPositiveAndBelow (ch, kNumChannels))
            return false;

        auto& chain = chains[(size_t) ch];

        if (! isPositiveAndBelow (slot, (int) chain.size()))
            return false;

        return chain[(size_t) slot]->bypass;
    }

    // Move a MESMA instância (áudio/estado/descrição) entre slots.
    // Mesma coluna ou slot ocupado em outra coluna: troca as duas posições.
    // Slot vazio em outra coluna: remove da origem e insere na posição (limitada ao fim).
    bool movePlugin (int fromCh, int fromIndex, int toCh, int toIndex)
    {
        if (! isPositiveAndBelow (fromCh, kNumChannels)
             || ! isPositiveAndBelow (toCh, kNumChannels)
             || fromIndex < 0 || toIndex < 0 || toIndex >= kMaxPluginsPerChannel)
            return false;

        if (fromCh == toCh && fromIndex == toIndex)
            return false;

        {
            const SpinLock::ScopedLockType sl (lock);
            auto& srcChain = chains[(size_t) fromCh];
            auto& dstChain = chains[(size_t) toCh];

            if (! isPositiveAndBelow (fromIndex, (int) srcChain.size()))
                return false;

            auto captureState = [] (Slot* slot)
            {
                if (slot != nullptr && slot->instance != nullptr)
                {
                    MemoryBlock state;
                    slot->instance->getStateInformation (state);
                    slot->lastState = state;
                }
            };

            captureState (srcChain[(size_t) fromIndex].get());

            if (fromCh == toCh)
            {
                if (toIndex < (int) srcChain.size())
                {
                    captureState (srcChain[(size_t) toIndex].get());
                    std::swap (srcChain[(size_t) fromIndex], srcChain[(size_t) toIndex]);
                }
                else
                {
                    if (fromIndex == (int) srcChain.size() - 1)
                        return false;

                    auto moved = std::move (srcChain[(size_t) fromIndex]);
                    srcChain.erase (srcChain.begin() + fromIndex);
                    srcChain.push_back (std::move (moved));
                }
            }
            else if (toIndex < (int) dstChain.size())
            {
                captureState (dstChain[(size_t) toIndex].get());
                std::swap (srcChain[(size_t) fromIndex], dstChain[(size_t) toIndex]);
            }
            else
            {
                if ((int) dstChain.size() >= kMaxPluginsPerChannel)
                    return false;

                auto moved = std::move (srcChain[(size_t) fromIndex]);
                srcChain.erase (srcChain.begin() + fromIndex);

                const int insertIndex = jmin (toIndex, (int) dstChain.size());
                dstChain.insert (dstChain.begin() + insertIndex, std::move (moved));
            }

            auto rebuildSessionChain = [this] (int ch)
            {
                auto& descriptions = session[ch].chain;
                descriptions.clear();

                for (auto& slot : chains[(size_t) ch])
                    descriptions.add (slot->desc);
            };

            rebuildSessionChain (fromCh);
            if (toCh != fromCh)
                rebuildSessionChain (toCh);
        }

        if (onPluginStateChanged)
            onPluginStateChanged();

        return true;
    }

    // Reconstroi as descrições visíveis de um canal a partir das cadeias do Player.
    void syncSessionChain (int ch)
    {
        if (! isPositiveAndBelow (ch, kNumChannels))
            return;

        const SpinLock::ScopedLockType sl (lock);
        auto& descriptions = session[ch].chain;
        descriptions.clear();

        for (auto& slot : chains[(size_t) ch])
            descriptions.add (slot->desc);
    }

    // Snapshot da cadeia (descrições + estados + bypass) para copiar/colar entre canais.
    struct ChainEntry
    {
        PluginDescription desc;
        MemoryBlock state;
        bool bypass = false;
    };

    struct ChainSnapshot
    {
        std::vector<ChainEntry> entries;
        int sourceChannel = -1;
    };

    ChainSnapshot copyChain (int ch) const
    {
        ChainSnapshot snap;
        snap.sourceChannel = ch;

        if (! isPositiveAndBelow (ch, kNumChannels))
            return snap;

        std::vector<Slot*> slots;

        {
            const SpinLock::ScopedLockType sl (lock);

            for (auto& sp : chains[(size_t) ch])
                slots.push_back (sp.get());
        }

        for (auto* s : slots)
        {
            ChainEntry e;
            e.desc = s->desc;
            e.bypass = s->bypass;

            MemoryBlock state;

            {
                // getStateInformation sob a trava: nunca em paralelo com processBlock.
                const SpinLock::ScopedLockType sl (lock);

                if (s->instance != nullptr)
                    s->instance->getStateInformation (state);
            }

            e.state = state.isEmpty() ? s->lastState : state;
            snap.entries.push_back (std::move (e));
        }

        return snap;
    }

    // Substitui a cadeia do canal pelo snapshot (recria plugins e reaplica estados).
    bool pasteChain (int ch, const ChainSnapshot& snap)
    {
        if (! isPositiveAndBelow (ch, kNumChannels) || snap.entries.empty())
            return false;

        closeEditor();   // a janela de um plugin da cadeia antiga precisa fechar antes de destruir

        {
            std::vector<std::unique_ptr<Slot>> old;

            {
                const SpinLock::ScopedLockType sl (lock);
                old = std::move (chains[(size_t) ch]);
                chains[(size_t) ch].clear();
            }

            for (auto& s : old)
                if (s->instance != nullptr)
                    s->instance->releaseResources();
        }

        session[ch].chain.clear();

        for (auto& e : snap.entries)
        {
            if (addPlugin (ch, e.desc, e.state, e.bypass))
                session[ch].chain.add (e.desc);
        }

        if (onPluginStateChanged)
            onPluginStateChanged();

        return true;
    }

    void removePlugin (int ch, int index)
    {
        if (! isPositiveAndBelow (ch, kNumChannels))
            return;

        closeEditor();   // a janela do plugin precisa fechar antes de o plugin ser destruído

        std::unique_ptr<Slot> removed;

        {
            const SpinLock::ScopedLockType sl (lock);
            auto& chain = chains[(size_t) ch];

            if (! isPositiveAndBelow (index, (int) chain.size()))
                return;

            removed = std::move (chain[(size_t) index]);
            chain.erase (chain.begin() + index);
        }

        if (removed != nullptr && removed->instance != nullptr)
            removed->instance->releaseResources();

        if (onPluginStateChanged)
            onPluginStateChanged();
    }

    void openEditor (int ch, int index)
    {
        // Nunca abrir antes de a instância ficar pronta (carregamento assíncrono).
        if (pluginSlotState (ch, index) != PluginSlotState::Ready)
        {
            if (onError)
                onError (TRANS ("O plugin ainda está carregando ou falhou ao abrir."));

            return;
        }

        AudioPluginInstance* instance = nullptr;

        {
            const SpinLock::ScopedLockType sl (lock);
            auto& chain = chains[(size_t) ch];

            if (isPositiveAndBelow (index, (int) chain.size()))
                instance = chain[(size_t) index]->instance.get();
        }

        if (instance == nullptr)
        {
            if (onError)
                onError (TRANS ("O plugin ainda está carregando ou falhou ao abrir."));

            return;
        }

        // Fechar/trocar de editor também persiste o estado atual imediatamente.
        if (editorWindow != nullptr && onEditorClosed)
            onEditorClosed();

        closeEditor();

        if (auto* editor = instance->createEditorIfNeeded())
            editorWindow = std::make_unique<PluginEditorWindow> (editor, instance->getName(),
                [this] { if (onEditorClosed) onEditorClosed(); });
        else if (onError)
            onError (TRANS ("Este plugin não tem interface própria."));
    }

    void closeEditor() { editorWindow.reset(); }

    //==========================================================================
    // 0.3.1: salvar e restaurar cadeias de plugins (e, quando disponível, o estado de cada um).
    std::unique_ptr<XmlElement> createChainsXml()
    {
        auto root = std::make_unique<XmlElement> ("chains");

        // Ponteiros copiados sob a trava; getStateInformation (por slot, abaixo) também
        // roda sob a trava curta — nunca em paralelo com o processBlock da thread de áudio.
        std::array<std::vector<Slot*>, kNumChannels> snapshot;

        {
            const SpinLock::ScopedLockType sl (lock);

            for (int ch = 0; ch < kNumChannels; ++ch)
                for (auto& sp : chains[(size_t) ch])
                    snapshot[(size_t) ch].push_back (sp.get());
        }

        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            auto* cx = root->createNewChildElement ("channel");
            cx->setAttribute ("index", ch);

            for (auto* s : snapshot[(size_t) ch])
            {
                auto* px = cx->createNewChildElement ("plugin");

                if (auto descXml = s->desc.createXml())
                    px->addChildElement (descXml.release());

                px->setAttribute ("bypass", s->bypass ? 1 : 0);

                // Estado interno atual; se o plugin ainda carrega, usa o último conhecido.
                // getStateInformation sob a trava (curta): nunca em paralelo com processBlock.
                if (s->instance != nullptr)
                {
                    MemoryBlock state;

                    {
                        const SpinLock::ScopedLockType sl (lock);
                        s->instance->getStateInformation (state);
                    }

                    s->lastState = state;
                    px->setAttribute ("state", state.toBase64Encoding());
                }
                else if (! s->lastState.isEmpty())
                {
                    px->setAttribute ("state", s->lastState.toBase64Encoding());
                }
            }
        }

        return root;
    }

    // Limpa TODAS as cadeias (plugins carregados + lista da sessão).
    void resetChains()
    {
        closeEditor();
        removeAllPlugins();

        for (int ch = 0; ch < kNumChannels; ++ch)
            session[ch].chain.clear();
    }

    void restoreChains (const XmlElement& xml)
    {
        // Reabrir projeto não pode DUPLICAR plugins: limpa cadeias atuais antes.
        resetChains();

        for (auto* cx : xml.getChildWithTagNameIterator ("channel"))
        {
            const int ch = cx->getIntAttribute ("index", -1);

            if (! isPositiveAndBelow (ch, kNumChannels))
                continue;

            for (auto* px : cx->getChildWithTagNameIterator ("plugin"))
            {
                PluginDescription desc;

                // JUCE salva a descrição como primeiro filho
                if (auto* dx = px->getFirstChildElement())
                    desc.loadFromXml (*dx);

                if (desc.name.isEmpty())
                    continue;

                // Estado interno salvo (base64). Reaplicado depois que o plugin carrega.
                MemoryBlock savedState;
                const String stateB64 = px->getStringAttribute ("state");

                if (stateB64.isNotEmpty())
                    savedState.fromBase64Encoding (stateB64);

                if (! addPlugin (ch, desc, savedState, px->getBoolAttribute ("bypass")))
                    continue;

                // Lista visível + usada por aplicarRegraDaUsb/chainSignature/salvar.
                session[ch].chain.add (desc);
            }
        }
    }

    //==========================================================================
    void audioDeviceAboutToStart (AudioIODevice* device) override
    {
        sampleRate = device->getCurrentSampleRate();
        blockSize = device->getCurrentBufferSizeSamples();

        prepareKWeighting (sampleRate.load());

        for (auto& v : masterPeakDb)  v.store (-90.0f, std::memory_order_relaxed);
        for (auto& v : masterLevelDb) v.store (-90.0f, std::memory_order_relaxed);
        masterLufs.store (-70.0f, std::memory_order_relaxed);
        masterLevelState[0] = masterLevelState[1] = -90.0f;
        masterPeakHold[0] = masterPeakHold[1] = 0.0f;
        lufsEnergy = 0.0;
        lufsSum = 0.0;
        kState = {};

        const int capacity = jmax (4096, blockSize.load());
        const SpinLock::ScopedLockType sl (lock);

        monoBuffer.setSize (1, capacity);
        workBuffer.setSize (8, capacity);
        timelineBuffer.setSize (kNumChannels, capacity);
        maxBlock = capacity;

        // Teste de loopback: buffers pré-alocados (a thread de áudio nunca aloca).
        loopbackSignal = LatencyTools::Loopback::makeProbeSignal();
        const int probeMaxLag = LatencyTools::Loopback::maxLagSamples (sampleRate.load());
        loopbackMaxLagSamples.store (probeMaxLag, std::memory_order_relaxed);
        loopbackCapture.assign (loopbackSignal.size() + (size_t) probeMaxLag, 0.0f);
        loopbackPos = 0;
        loopbackState.store (0, std::memory_order_release);

        for (auto& src : sources)
            if (src.buffered != nullptr)
                src.buffered->prepareToPlay (blockSize.load(), fileRate);

        // NÃO chamar timelineSource->prepareToPlay direto: realocaria scratch/
        // sampleRate enquanto a thread de leitura pode estar renderizando.
        // O buffered já faz isso com segurança (para o cliente da thread antes).
        if (timelineBuffered != nullptr)
            timelineBuffered->prepareToPlay (blockSize.load(), sampleRate.load());

        for (auto& chain : chains)
            for (auto& s : chain)
                if (s->instance != nullptr)
                    preparePlugin (*s->instance);
    }

    void audioDeviceStopped() override
    {
        sampleRate = 0.0;
        loopbackState.store (0, std::memory_order_release);

        for (auto& l : rtaLevelDb)
            l.store (-90.0f, std::memory_order_relaxed);

        for (auto& p : rtaPeak)
            p.store (0.0f, std::memory_order_relaxed);

        for (auto& l : outLevelDb)
            l.store (-90.0f, std::memory_order_relaxed);

        for (auto& s : outLevelState)
            s = -90.0f;
    }

    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const AudioIODeviceCallbackContext&) override
    {
        // Denormais (números minúsculos) podem disparar a CPU em alguns plugins; com buffer de 32 isso estoura.
        juce::ScopedNoDenormals noDenormals;

        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                FloatVectorOperations::clear (outputChannelData[ch], numSamples);

        // Na thread de áudio: se o lock estiver ocupado, só pula o bloco.
        const SpinLock::ScopedTryLockType sl (lock);

        if (! sl.isLocked() || numSamples > maxBlock)
        {
            injectPinkNoise (outputChannelData, numOutputChannels, numSamples);
            return;
        }

        // ---- TESTE DE LOOPBACK: captura a entrada crua e injeta o sinal na saída ----
        int loopbackBlockPos = -1;
        {
            int st = loopbackState.load (std::memory_order_acquire);

            if (st == 1)
            {
                loopbackPos = 0;
                int expected = 1;

                // CAS (sem bloqueio): não sobrescreve um cancelamento feito na
                // thread de mensagens (estado 0) com o início da captura.
                if (loopbackState.compare_exchange_strong (expected, 2, std::memory_order_acq_rel))
                    st = 2;
                else
                    st = expected;
            }

            if (st == 2)
            {
                loopbackBlockPos = loopbackPos;
                const int inCh = loopbackInCh.load (std::memory_order_relaxed);
                const int capLen = (int) loopbackCapture.size();
                const float* in = (inputChannelData != nullptr && inCh >= 0 && inCh < numInputChannels)
                                    ? inputChannelData[inCh] : nullptr;

                float blockPeak = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const int pos = loopbackBlockPos + i;
                    const float v = in != nullptr ? in[i] : 0.0f;

                    if (pos < capLen)
                        loopbackCapture[(size_t) pos] = v;

                    const float a = v < 0.0f ? -v : v;
                    if (a > blockPeak)
                        blockPeak = a;
                }

                // Pico de retorno (máximo acumulado) pro medidor da UI ler.
                if (blockPeak > loopbackInputPeak.load (std::memory_order_relaxed))
                    loopbackInputPeak.store (blockPeak, std::memory_order_relaxed);
            }
        }

        // Injeta o probe (se medindo) e avança a captura. Chamado antes de TODO return.
        auto finishLoopbackBlock = [&] (float* const* outputs, int nOut, int n)
        {
            if (loopbackBlockPos < 0)
                return;

            // Injeção direta na saída só quando NÃO está medindo através da
            // cadeia (chainCh < 0). No modo "com plugins" o probe já foi somado
            // no monoBuffer antes do processChain (lá no loop ao vivo).
            const int chainCh = loopbackChainCh.load (std::memory_order_relaxed);

            if (chainCh < 0)
            {
                const int outCh = loopbackOutCh.load (std::memory_order_relaxed);
                float* out = (outputs != nullptr && outCh >= 0 && outCh < nOut) ? outputs[outCh] : nullptr;
                const int probeLen = (int) loopbackSignal.size();

                if (out != nullptr)
                {
                    for (int i = 0; i < n; ++i)
                    {
                        const int pos = loopbackBlockPos + i;

                        if (pos < probeLen)
                            out[i] += loopbackSignal[(size_t) pos];
                    }
                }
            }

            const int newPos = loopbackBlockPos + n;

            if (newPos >= (int) loopbackCapture.size())
            {
                loopbackPos = 0;
                int expected = 2;

                // Só publica "Done" se ainda estiver rodando (não sobrescreve
                // um cancelamento concorrente da thread de mensagens).
                loopbackState.compare_exchange_strong (expected, 3, std::memory_order_acq_rel);
            }
            else
            {
                loopbackPos = newPos;
            }
        };

        // ---- ENTRADA AO VIVO -> PLUGINS -> SAÍDA USB ----
        // MONITORAR ao vivo SEMPRE (mesmo gravando + reproduzindo!); `recorder` grava crua separado; NÃO muta saída.
        // Só canais com plugin processam; sem plugin mesa usa entrada física.
        if (inputChannelData != nullptr)
        {
            const int nCh = jmin (numInputChannels, numOutputChannels, kNumInputChannels);   // 16 mono + stereo17/18

            // RTA / analisador: guarda o sinal de entrada cru (PRE-EQ) de cada canal
            // num ring buffer sem alocar na thread de áudio.
            // Percorre os 18 canais internos (16 mono + L/R do AUX estéreo) para o
            // medidor da AUX mostrar os dois lados; a cadeia de plugins continua
            // limitada a kNumInputChannels (16 mono + canal 17).
            for (int ch = 0; ch < jmin (numInputChannels, numOutputChannels, kNumChannels); ++ch)
            {
                if (inputChannelData[ch] == nullptr)
                    continue;

                auto& ring = rtaRing[(size_t) ch];
                const int w = rtaWrite[(size_t) ch].load (std::memory_order_relaxed);
                const int mask = kRtaSize - 1;

                for (int i = 0; i < numSamples; ++i)
                    ring[(size_t) ((w + i) & mask)] = inputChannelData[ch][i];

                rtaWrite[(size_t) ch].store ((w + numSamples) & mask, std::memory_order_relaxed);

                // pico + RMS (dB) para o medidor e o marcador de sinal no Gate/Comp
                float peak = 0.0f, sumSq = 0.0f;
                for (int i = 0; i < numSamples; ++i)
                {
                    const float v = inputChannelData[ch][i];
                    peak = jmax (peak, std::abs (v));
                    sumSq += v * v;
                }

                const float oldPeak = rtaPeak[(size_t) ch].load (std::memory_order_relaxed);
                rtaPeak[(size_t) ch].store (jmax (peak, oldPeak * 0.92f), std::memory_order_relaxed);

                const float rms = std::sqrt (sumSq / (float) jmax (1, numSamples));
                const float levelDb = 20.0f * std::log10 (jmax (1.0e-6f, rms));
                const float prevLevel = rtaLevelDb[(size_t) ch].load (std::memory_order_relaxed);
                const float coeff = levelDb > prevLevel ? 0.45f : 0.10f;   // ataque rápido, release suave
                rtaLevelDb[(size_t) ch].store (prevLevel + (levelDb - prevLevel) * coeff,
                                               std::memory_order_relaxed);
            }

            for (int ch = 0; ch < nCh; ++ch)
            {
                if (chains[(size_t) ch].empty())
                    continue;

                if (inputChannelData[ch] == nullptr || outputChannelData[ch] == nullptr)
                    continue;

                monoBuffer.clear (0, numSamples);
                monoBuffer.copyFrom (0, 0, inputChannelData[ch], numSamples);

                // Loopback "com plugins": injeta o probe ANTES da cadeia, pra que
                // ele atravesse os plugins do canal e a latência medida inclua o
                // processamento real. Só no canal escolhido e só medindo.
                if (loopbackBlockPos >= 0
                     && ch == loopbackChainCh.load (std::memory_order_relaxed))
                {
                    const int probeLen = (int) loopbackSignal.size();
                    float* mb = monoBuffer.getWritePointer (0);

                    for (int i = 0; i < numSamples; ++i)
                    {
                        const int pos = loopbackBlockPos + i;

                        if (pos < probeLen)
                            mb[i] += loopbackSignal[(size_t) pos];
                    }
                }

                processChain (ch, numSamples);

                if (channelAudible (ch))
                {
                    if (playing.load()) FloatVectorOperations::add (outputChannelData[ch], monoBuffer.getReadPointer (0), numSamples);   // +timeline, não corta
                    else FloatVectorOperations::copy (outputChannelData[ch], monoBuffer.getReadPointer (0), numSamples);
                }
            }
        }

        // NÃO tocar timeline sem comando! `playing` gate OUTPUT. `timelineBuffered` avança só quando `playing`.
        if (! playing.load())
        {
            applyMasterProcessing (outputChannelData, numOutputChannels, numSamples);
            finishLoopbackBlock (outputChannelData, numOutputChannels, numSamples);
            injectPinkNoise (outputChannelData, numOutputChannels, numSamples);
            return;
        }

        // ---- MIDI externo por faixa (comandos MIDI; separado de audio/CLICK) ----
        if (timelineMode.load())
        {
            const double midiSampleRate = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
            const int64 midiBlockStartSample = position.load();
            const double midiBlockStartSec = (double) midiBlockStartSample / midiSampleRate;
            const double midiBlockEndSec = midiBlockStartSec + (double) numSamples / midiSampleRate;
            renderMidiBlock (midiBlockStartSec, midiBlockEndSec, numSamples, midiSampleRate);
            renderMidiClockBlock (midiBlockStartSec, midiBlockEndSec, numSamples, midiSampleRate);
        }

        // ---- REPRODUÇÃO DA TIMELINE (projeto Reaper importado) ----
        if (timelineMode.load())
        {
            if (timelineBuffered != nullptr)
            {
                timelineBuffer.clear (0, numSamples);
                AudioSourceChannelInfo tinfo (&timelineBuffer, 0, numSamples);
                timelineBuffered->getNextAudioBlock (tinfo);

                const int nOut = jmin (numOutputChannels, timelineBuffer.getNumChannels());

                //
                for (int ch = 0; ch < nOut; ++ch)
                    if (outputChannelData[ch] != nullptr)
                        FloatVectorOperations::add (outputChannelData[ch],
                                                    timelineBuffer.getReadPointer (ch), numSamples);

                const int64 total = timelineBuffered->getTotalLength();
                const int64 pos = total > 0 ? timelineBuffered->getNextReadPosition() : 0;
                const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;

                if (timelineLoop.load() && timelineLoopEndSec.load() > timelineLoopStartSec.load())
                {
                    const int64 loopStart = (int64) (timelineLoopStartSec.load() * sr);
                    const int64 loopEnd = (int64) (timelineLoopEndSec.load() * sr);

                    if (total > 0 && pos >= loopEnd)
                        timelineBuffered->setNextReadPosition (loopStart);
                }
                else if (total > 0 && pos >= total)
                {
                    // GRAVAÇÃO/overdub: NÃO parar `playing` no fim (playhead deve andar enquanto grava);
                    // continua `position`, não reseta.
                    // mantém `playing=true`; `timelineBuffered` continua avançando (silêncio além do conteúdo)
                    // onFinished só na TRANSIÇÃO p/ o fim (1x por chegada; seek/play rearman):
                    // sem isso, disparava todo bloco e saturava a thread de mensagens.
                    if (! endSignalled.exchange (true))
                        triggerAsyncUpdate();
                }
            }

            applyMasterProcessing (outputChannelData, numOutputChannels, numSamples);
            finishLoopbackBlock (outputChannelData, numOutputChannels, numSamples);
            injectPinkNoise (outputChannelData, numOutputChannels, numSamples);
            return;
        }

        // ---- REPRODUÇÃO: cada faixa toca na sua saída ----
        for (auto& src : sources)
        {
            if (src.buffered == nullptr)
                continue;

            // Sem saída física p/ esta faixa (0 outputs, ou canal além do
            // dispositivo): não toca nela — NUNCA clamp p/ a última saída
            // (jlimit(0,-1,...) com 0 canais virava índice -1).
            const int outCh = src.outputChannel;

            if (outCh < 0 || outCh >= numOutputChannels || outputChannelData[outCh] == nullptr)
                continue;

            monoBuffer.clear (0, numSamples);
            AudioSourceChannelInfo info (&monoBuffer, 0, numSamples);
            src.buffered->getNextAudioBlock (info);

            // Gravação é crua; só aplica plugins se "processar plugins" estiver ligado.
            if (processPluginsOnPlayback.load())
                processChain (outCh, numSamples);

            if (sourceAudible (src))
                FloatVectorOperations::add (outputChannelData[outCh], monoBuffer.getReadPointer (0), numSamples);
        }

        const int64 newPosition = position.load() + numSamples;
        position = newPosition;

        if (newPosition >= totalLength.load())
        {
            playing = false;
            midiRouter.panic();
            triggerAsyncUpdate();
        }

        applyMasterProcessing (outputChannelData, numOutputChannels, numSamples);
        finishLoopbackBlock (outputChannelData, numOutputChannels, numSamples);
        injectPinkNoise (outputChannelData, numOutputChannels, numSamples);
    }

private:
    struct TrackSource
    {
        std::unique_ptr<AudioFormatReaderSource> reader;
        std::unique_ptr<BufferingAudioSource> buffered;   // declarado depois: destruído antes do reader
        int trackIndex = -1;        // índice em session.trackDefs (-1 = sem faixa associada)
        int outputChannel = 0;      // saída USB da mesa (0..17)
    };

    // Snapshot de mute/solo publicado pela thread de mensagens: a thread de
    // áudio nunca lê session.trackDefs/session[ch] direto (a UI realoca o
    // vetor enquanto o áudio lê -> UAF). Ver publishAudibility().
    struct AudibilitySnapshot
    {
        std::vector<char> trackMuted, trackSolo;              // por índice em session.trackDefs
        std::array<char, kNumChannels> channelMuted {}, channelSolo {};
        bool anyTrackSolo = false, anyChannelSolo = false;
    };

    struct Slot
    {
        Slot (int i, const PluginDescription& d, const MemoryBlock& initialState = {})
            : id (i), desc (d), lastState (initialState) {}

        int id;
        PluginDescription desc;
        std::unique_ptr<AudioPluginInstance> instance;
        MemoryBlock lastState;   // último estado conhecido (getStateInformation)
        bool bypass = false;
        PluginSlotState state = PluginSlotState::Loading;   // até a instância ficar pronta
        String loadError;
    };

    // Mute/solo por faixa (aba Gravação) para a reprodução.
    // Lê SÓ o snapshot publicado (publishAudibility): nunca a Session direto daqui.
    bool sourceAudible (const TrackSource& src) const
    {
        const auto snap = std::atomic_load (&audibility);

        if (snap != nullptr && src.trackIndex >= 0 && (size_t) src.trackIndex < snap->trackMuted.size())
        {
            if (snap->trackMuted[(size_t) src.trackIndex] != 0)
                return false;

            if (snap->anyTrackSolo && snap->trackSolo[(size_t) src.trackIndex] == 0)
                return false;

            return true;
        }

        return channelAudible (src.outputChannel);
    }

    // DAW: muted/solo por canal físico (snapshot, idem acima).
    bool channelAudible (int ch) const
    {
        if (ch < 0 || ch >= kNumChannels) return true;

        const auto snap = std::atomic_load (&audibility);

        if (snap == nullptr)
            return true;

        if (snap->channelMuted[(size_t) ch] != 0)
            return false;

        if (snap->anyChannelSolo && snap->channelSolo[(size_t) ch] == 0)
            return false;

        return true;
    }

    // O áudio de cada canal é mono. Os plugins recebem o mesmo sinal em todos os canais
    // de entrada e as saídas são somadas de volta em mono.
    void processChain (int ch, int n)
    {
        for (auto& sp : chains[(size_t) ch])
        {
            auto* inst = sp->instance.get();

            if (inst == nullptr || sp->bypass || bypassAll.load())
                continue;

            const int nIn  = inst->getTotalNumInputChannels();
            const int nOut = inst->getTotalNumOutputChannels();
            const int nCh  = jlimit (1, workBuffer.getNumChannels(), jmax (nIn, nOut));

            for (int c = 0; c < nCh; ++c)
                workBuffer.copyFrom (c, 0, monoBuffer, 0, 0, n);

            AudioBuffer<float> view (workBuffer.getArrayOfWritePointers(), nCh, n);
            midi.clear();
            inst->processBlock (view, midi);

            const int outUsed = jlimit (1, nCh, nOut);
            auto* dst = monoBuffer.getWritePointer (0);
            FloatVectorOperations::copy (dst, view.getReadPointer (0), n);

            for (int c = 1; c < outUsed; ++c)
                FloatVectorOperations::add (dst, view.getReadPointer (c), n);

            if (outUsed > 1)
                FloatVectorOperations::multiply (dst, 1.0f / (float) outUsed, n);
        }
    }

    //==========================================================================
    // Master do DAW: mono de escuta + medidor de pico/RMS + LUFS momentâneo.
    // Roda na thread de áudio, sem alocar: só estado de tamanho fixo + atomics.
    struct Biquad { float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f; };

    void prepareKWeighting (double sr)
    {
        if (sr <= 0.0)
            return;

        // ITU-R BS.1770: high-shelf (1) + high-pass (2).
        constexpr double f0h = 1681.974450955533, Gh = 3.999843853973347, Qh = 0.7071752369554196;
        double K = std::tan (juce::MathConstants<double>::pi * f0h / sr);
        const double Vh = std::pow (10.0, Gh / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        double a0 = 1.0 + K / Qh + K * K;
        kStage1.b0 = (float) ((Vh + Vb * K / Qh + K * K) / a0);
        kStage1.b1 = (float) (2.0 * (K * K - Vh) / a0);
        kStage1.b2 = (float) ((Vh - Vb * K / Qh + K * K) / a0);
        kStage1.a1 = (float) (2.0 * (K * K - 1.0) / a0);
        kStage1.a2 = (float) ((1.0 - K / Qh + K * K) / a0);

        constexpr double f0p = 38.13547087602444, Qp = 0.5003270373238773;
        K = std::tan (juce::MathConstants<double>::pi * f0p / sr);
        a0 = 1.0 + K / Qp + K * K;
        kStage2.b0 = (float) (1.0 / a0);
        kStage2.b1 = (float) (-2.0 / a0);
        kStage2.b2 = (float) (1.0 / a0);
        kStage2.a1 = (float) (2.0 * (K * K - 1.0) / a0);
        kStage2.a2 = (float) ((1.0 - K / Qp + K * K) / a0);
    }

    static float biquad (const Biquad& f, float x, float& z1, float& z2)
    {
        const float y = f.b0 * x + z1;
        z1 = f.b1 * x - f.a1 * y + z2;
        z2 = f.b2 * x - f.a2 * y;
        return y;
    }

    void applyMasterProcessing (float* const* out, int numOut, int n)
    {
        if (out == nullptr || numOut <= 0 || out[0] == nullptr || n <= 0)
            return;

        // ---- VU de SAÍDA por canal USB: mede o que o app envia à mesa ----
        // (Click/guia/VS e monitoração). Mesmo esquema do RTA de entrada:
        // smooth só neste lado da thread, publicado em atomics p/ a UI.
        for (int ch = 0; ch < juce::jmin (numOut, kNumChannels); ++ch)
        {
            auto* data = out[ch];

            if (data == nullptr)
                continue;

            double sumSq = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const float v = data[i];
                sumSq += (double) v * (double) v;
            }

            const float rms = std::sqrt ((float) (sumSq / (double) n));
            const float levelDb = juce::Decibels::gainToDecibels (rms, -90.0f);
            const float prev = outLevelState[(size_t) ch];
            const float coeff = levelDb > prev ? 0.45f : 0.10f;   // ataque rápido, release suave
            outLevelState[(size_t) ch] = prev + (levelDb - prev) * coeff;
            outLevelDb[(size_t) ch].store (outLevelState[(size_t) ch], std::memory_order_relaxed);
        }

        if (masterMono.load (std::memory_order_relaxed) && numOut >= 2 && out[1] != nullptr)
        {
            for (int i = 0; i < n; ++i)
            {
                const float m = 0.5f * (out[0][i] + out[1][i]);
                out[0][i] = m;
                out[1][i] = m;
            }
        }

        if (! masterMeterEnabled.load (std::memory_order_relaxed))
            return;

        const int nCh = juce::jmin (2, numOut);

        for (int c = 0; c < nCh; ++c)
        {
            auto* data = out[c];
            if (data == nullptr)
                continue;

            float z1a = kState[(size_t) c][0][0], z2a = kState[(size_t) c][0][1];
            float z1b = kState[(size_t) c][1][0], z2b = kState[(size_t) c][1][1];
            float peak = 0.0f;
            double sumSq = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const float x = data[i];
                peak = juce::jmax (peak, std::abs (x));
                sumSq += (double) x * (double) x;
                const float y = biquad (kStage2, biquad (kStage1, x, z1a, z2a), z1b, z2b);
                lufsSum += (double) y * (double) y;
            }

            kState[(size_t) c][0][0] = z1a; kState[(size_t) c][0][1] = z2a;
            kState[(size_t) c][1][0] = z1b; kState[(size_t) c][1][1] = z2b;

            const float rms = std::sqrt ((float) (sumSq / (double) n));
            const float levelDb = juce::Decibels::gainToDecibels (rms, -90.0f);
            const float prev = masterLevelState[c];
            const float coeff = levelDb > prev ? 0.45f : 0.10f;   // ataque rápido, release suave
            masterLevelState[c] = prev + (levelDb - prev) * coeff;
            masterLevelDb[(size_t) c].store (masterLevelState[c], std::memory_order_relaxed);

            masterPeakHold[c] = juce::jmax (peak, masterPeakHold[c] * 0.92f);
            masterPeakDb[(size_t) c].store (juce::Decibels::gainToDecibels (masterPeakHold[c], -90.0f),
                                           std::memory_order_relaxed);
        }

        const double sr = sampleRate.load (std::memory_order_relaxed);

        if (sr > 0.0)
        {
            const double blockSec = (double) n / sr;
            const double meanSq = lufsSum / (double) n;   // soma dos canais (BS.1770)
            lufsSum = 0.0;

            // Janela momentânea de 400 ms aproximada por média exponencial.
            const double alpha = juce::jlimit (0.0, 1.0, blockSec / 0.4);
            lufsEnergy += (meanSq - lufsEnergy) * alpha;
            masterLufs.store ((float) (-0.691 + 10.0 * std::log10 (juce::jmax (1.0e-12, lufsEnergy))),
                              std::memory_order_relaxed);
        }
    }

    void preparePlugin (AudioPluginInstance& p)
    {
        const double sr = sampleRate.load() > 0.0 ? sampleRate.load() : 48000.0;
        const int bs = blockSize.load();

        p.releaseResources();

        // Tenta o layout estéreo (a maioria dos plugins espera isso)
        if (p.getBusCount (true) > 0 && p.getBusCount (false) > 0)
        {
            auto layout = p.getBusesLayout();
            layout.getMainInputChannelSet()  = AudioChannelSet::stereo();
            layout.getMainOutputChannelSet() = AudioChannelSet::stereo();

            if (p.checkBusesLayoutSupported (layout))
                p.setBusesLayout (layout);
        }

        p.setPlayConfigDetails (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels(), sr, bs);
        p.prepareToPlay (sr, bs);
    }

    void removeAllPlugins()
    {
        std::array<std::vector<std::unique_ptr<Slot>>, kNumChannels> old;

        {
            const SpinLock::ScopedLockType sl (lock);
            for (size_t i = 0; i < chains.size(); ++i)
                old[i] = std::move (chains[i]);
        }

        for (auto& chain : old)
            for (auto& s : chain)
                if (s->instance != nullptr)
                    s->instance->releaseResources();
    }

    void unload()
    {
        std::vector<TrackSource> old;

        {
            const SpinLock::ScopedLockType sl (lock);
            sources.swap (old);
            totalLength = 0;
            position = 0;
        }

        clearTimeline();
    }

    void clearTimeline()
    {
        std::unique_ptr<TimelineSource> oldSource;
        std::unique_ptr<BufferingAudioSource> oldBuffered;

        {
            const SpinLock::ScopedLockType sl (lock);
            oldBuffered = std::move (timelineBuffered);
            oldSource = std::move (timelineSource);
            timelineMode = false;
            timelineLengthSeconds = 0.0;
        }

        // oldBuffered é destruído antes de oldSource (ordem inversa de declaração).
    }

    void registerAudioFormats()
    {
        audioFormats.registerBasicFormats();

       #if JUCE_MAC
        // M4A/AAC e outros formatos do CoreAudio (o Reaper exporta neles).
        audioFormats.registerFormat (new CoreAudioFormat(), true);
       #endif
    }

    void handleAsyncUpdate() override
    {
        session.playing = false;
        session.sendChangeMessage();

        if (onFinished)
            onFinished();
    }

    Session& session;
    AudioPluginFormatManager& pluginFormats;
    AudioFormatManager audioFormats;
    TimeSliceThread readThread { "Leitura de audio" };

    mutable SpinLock lock;
    std::vector<TrackSource> sources;
    std::array<std::vector<std::unique_ptr<Slot>>, kNumChannels> chains;

    // Gain Reduction do compressor por canal (atualizado pela thread de áudio)
    std::array<float, kNumChannels> compGR {};

    // RTA / espectro: ring buffer de entrada crua (PRE-EQ) por canal.
    static constexpr int kRtaSize = 4096;   // potência de 2
    std::array<std::array<float, kRtaSize>, kNumChannels> rtaRing {};
    std::array<std::atomic<int>, kNumChannels> rtaWrite {};
    std::array<std::atomic<float>, kNumChannels> rtaPeak {};
    std::array<std::atomic<float>, kNumChannels> rtaLevelDb {};

    // VU de saída USB por canal (o que o app envia à mesa), lido pela UI.
    std::array<std::atomic<float>, kNumChannels> outLevelDb {};
    std::array<float, kNumChannels> outLevelState {};   // só a thread de áudio

    // Injeção de ruído rosa do AutoEQ na thread de áudio (lock-free, zero-alloc).
    // O ponteiro é definido na message thread e lido na audio thread.
    std::atomic<PinkNoiseGenerator*> pinkNoise_ { nullptr };

    // Referência do ruído rosa ENVIADO (o que foi somado à saída). Ring
    // buffer lock-free de potência de 2: escrito só pela audio thread,
    // lido pela message thread via copyPinkNoiseReferenceSamples().
    static constexpr int kRefSize = 16384;  // potência de 2 (4x o bloco de análise: sem volta do escritor)
    std::array<float, kRefSize> refRing {};
    std::atomic<int> refWrite { 0 };

public:
    // Define (ou limpa) o gerador de ruído rosa injetado na saída principal.
    // Thread-safe: atomic store; a thread de áudio só lê.
    void setPinkNoise (PinkNoiseGenerator* noise) { pinkNoise_.store (noise, std::memory_order_release); }

private:

    // Master do DAW (medidor/LUFS/mono): atomics lidos pela UI; estado fixo
    // tocado só pela thread de áudio.
    std::atomic<bool> masterMeterEnabled { false };
    std::atomic<bool> masterMono { false };
    std::array<std::atomic<float>, 2> masterPeakDb {};
    std::array<std::atomic<float>, 2> masterLevelDb {};
    std::atomic<float> masterLufs { -70.0f };
    float masterLevelState[2] { -90.0f, -90.0f };
    float masterPeakHold[2] { 0.0f, 0.0f };
    Biquad kStage1, kStage2;
    std::array<std::array<std::array<float, 2>, 2>, 2> kState {};
    double lufsEnergy = 0.0, lufsSum = 0.0;

    // Timeline do projeto. Declarado nesta ordem para o buffered ser destruído
    // antes da fonte (que ele referencia).
    std::unique_ptr<TimelineSource> timelineSource;
    std::unique_ptr<BufferingAudioSource> timelineBuffered;

    AudioBuffer<float> monoBuffer, workBuffer, timelineBuffer;
    MidiBuffer midi;
    MidiRouter midiRouter;
    Project::Data midiProject;
    int maxBlock = 0;
    int nextId = 1;
    double fileRate = 0.0;

    std::atomic<bool> playing { false };
    std::atomic<bool> processPluginsOnPlayback { false };   // gravação crua por padrão; checkbox liga processamento
    std::atomic<bool> bypassAll { false };                  // bypass geral (Pânico)
    std::atomic<int64> position { 0 }, totalLength { 0 };
    std::shared_ptr<const AudibilitySnapshot> audibility;   // acessado só via atomic_load/store
    std::atomic<bool> endSignalled { false };               // onFinished 1x por chegada ao fim (timeline)
    mutable std::atomic<double> lastTimelinePosSec { 0.0 }; // cache p/ getPositionSeconds sem bloquear
    std::shared_ptr<std::atomic<bool>> pluginCreationAlive { std::make_shared<std::atomic<bool>> (true) };
    std::atomic<double> sampleRate { 0.0 };
    std::atomic<int> blockSize { 512 };

    // Teste de loopback: buffers só realocados em audioDeviceAboutToStart (com
    // a thread de áudio parada); estado compartilhado por atomics. 0=Idle,
    // 1=Requested, 2=Running, 3=Done.
    std::vector<float> loopbackSignal, loopbackCapture;
    int loopbackPos = 0;   // só a thread de áudio (enquanto Running)
    std::atomic<int> loopbackState { 0 };
    std::atomic<int> loopbackOutCh { -1 }, loopbackInCh { -1 };
    std::atomic<int> loopbackChainCh { -1 };   // -1 = probe direto; >=0 = atravessa a cadeia
    std::atomic<int> loopbackMaxLagSamples { 0 };
    std::atomic<float> loopbackInputPeak { 0.0f };   // pico de retorno p/ medidor da UI

    std::atomic<bool> midiClockEnabled { false };
    std::atomic<bool> timelineMode { false };
    std::atomic<double> timelineLengthSeconds { 0.0 };
    std::atomic<bool> timelineLoop { false };
    std::atomic<double> timelineLoopStartSec { 0.0 }, timelineLoopEndSec { 0.0 };
    std::atomic<bool> clickEnabled { false };
    std::atomic<double> clickVolumeDb { -6.0 };
    std::atomic<int> clickOutput { kNumChannels - 1 };

    juce::File metronomeSoundFile;          // WAV do clique (vazio = sintetizado)
    double metronomeLengthSec = 0.0;        // duração do clique (M-/M+)

    // Injeta ruído rosa na saída `outCh` do bloco de áudio. Chamado dentro da
    // callback (audio thread) antes de cada return. Sem alocação, sem lock.
    inline void injectPinkNoise (float* const* outputs, int nOut, int n)
    {
        if (outputs == nullptr || n <= 0)
            return;

        auto* noise = pinkNoise_.load (std::memory_order_acquire);
        const bool active = (noise != nullptr) && noise->isActive();

        // Ring da referência enviada: avança sempre (zeros quando desligado)
        // para o bloco de referência ficar alinhado ao RTA no tempo.
        const int mask = kRefSize - 1;
        const int w = refWrite.load (std::memory_order_relaxed);

        float* out = (nOut > 0 && outputs[0] != nullptr) ? outputs[0] : nullptr;

        // Desligado/panicStop: não gera nem toca no buffer de saída.
        if (! active || out == nullptr)
        {
            for (int i = 0; i < n; ++i)
                refRing[(size_t) ((w + i) & mask)] = 0.0f;

            refWrite.store ((w + n) & mask, std::memory_order_release);
            return;
        }

        for (int i = 0; i < n; ++i)
        {
            const float s = noise->nextSample();
            refRing[(size_t) ((w + i) & mask)] = s;

            // O fade/panic pode terminar no meio do bloco: não escreve zeros.
            if (s != 0.0f)
                out[i] += s;
        }

        refWrite.store ((w + n) & mask, std::memory_order_release);
    }

    std::unique_ptr<PluginEditorWindow> editorWindow;
};
