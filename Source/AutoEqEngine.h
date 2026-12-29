#pragma once

#include "AutoEqModel.h"
#include "PinkNoise.h"

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <vector>

// ============================================================================
// Motor de medição do AutoEQ: RTA 1/3 de oitava (filtros biquad RBJ
// band-pass, mesmo approach do InspectorMath do projeto), ruído rosa,
// Auto-Gain, medição sequencial por saída e curva de correção de 31 bandas.
//
// Thread-safety:
//  - analyzeBlock() é chamado pela thread de áudio (zero alocação: só estado
//    fixo + atomics);
//  - o resto roda na thread de mensagens (message thread).
// ============================================================================

// Biquad (direta II transposta) usado pelos filtros de 1/3 de oitava.
struct AutoEqBiquad { float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f; };

// Limites da correção AutoEQ: faixa física COMPLETA do GEQ da mesa, -15..+15 dB
// (corte e reforço). NÃO há trava artificial em +3 dB — o limite nativo de
// reforço é +15 dB (teto físico OSC), confirmado em hardware (MR18V2 fw 1.26).
// autoEqComputeCorrection() clampeia a [-kAutoEqMaxCutDb, maxBoostDb]; o padrão
// é a faixa completa. O AutoEqModel::maxBoostDb() também é +15 dB por padrão.
inline constexpr float kAutoEqMaxBoostDb = 15.0f;   // limite nativo de reforço (+15 dB)
inline constexpr float kAutoEqMaxCutDb   = 15.0f;   // corte (-15 dB)
inline constexpr float kAutoEqFloorDb    = -120.0f;

// Curvas resultantes da comparação enviado (ruído rosa) x captado (microfone):
//  - beforeErrorDb: desvio MEDIDO (capturedShape - targetShape; "Antes");
//  - correctionDb:  ganho de GEQ = alvo - medido, clampeado a [-15, maxBoostDb];
//  - afterErrorDb:  residual (beforeError + correction; "Depois", ≈ 0 se flat);
//  - afterDb:       nível estimado depois (captado + correction).
struct AutoEqCurveCorrection
{
    std::array<float, 31> beforeErrorDb {};
    std::array<float, 31> correctionDb {};
    std::array<float, 31> afterErrorDb {};
    std::array<float, 31> afterDb {};
    bool hasSent = false;
    bool hasCaptured = false;
};

// `maxBoostDb` = limite de reforço ativo (faixa física completa do GEQ da mesa:
// padrão +15 dB; corte fixo -15 dB. Sem trava artificial em +3 dB).
AutoEqCurveCorrection autoEqComputeCorrection (const std::array<float, 31>& sentDb,
                                               const std::array<float, 31>& capturedDb,
                                               float maxBoostDb = kAutoEqMaxBoostDb);

class AutoEqEngine
{
public:
    using ProgressCallback = std::function<void (int stage, double progress, const juce::String& status)>;

    AutoEqEngine (AutoEqModel& model, PinkNoiseGenerator& noise);

    // ---------- Controle ----------
    bool isMeasuring() const { return measuring_.load (std::memory_order_acquire); }
    void stop();   // pede parada limpa (chamado da thread de mensagens)

    // ---------- RTA ----------
    // Analisa um bloco captado (microfone / canal RTA) e atualiza os níveis RMS
    // (dBFS) das 31 bandas de 1/3 de oitava e o último bloco para FFT. Zero alocação.
    void analyzeBlock (const float* samples, int n, double sampleRate);

    // Analisa um bloco de referência (ruído rosa efetivamente enviado ao
    // output pelo Player). Alimentado pelo ring buffer lock-free do Player.
    void analyzeReferenceBlock (const float* samples, int n, double sampleRate);

    // Níveis atuais das 31 bandas (dBFS), lidos pela UI.
    const std::array<float, 31>& rtaLevels() const { return rtaLevels_; }

    // Recalcula as curvas ao vivo via pocketfft (1/3 de oitava) a partir dos
    // últimos blocos captado/referência. Devolve true se havia algum bloco.
    bool updateLiveSpectrum();
    const std::array<float, 31>& liveSentDb() const { return liveSentDb_; }
    const std::array<float, 31>& liveCapturedDb() const { return liveCapturedDb_; }
    bool hasLiveSent() const { return referenceBlockFilled_; }
    bool hasLiveCaptured() const { return lastBlockFilled_; }

    // FFT 4096 + janela de Hann + energia por banda de 1/3 de oitava (20 Hz..20 kHz),
    // em dBFS. Pura e testável; sem estado interno. n <= 4096 (zero-padding).
    static std::array<float, 31> computeThirdOctaveBands (const float* samples, int n,
                                                           double sampleRate);

    // ---------- Auto-Gain (~5 s) no GANHO DO CANAL DE MEDIÇÃO ----------
    // Atua EXCLUSIVAMENTE no ganho do pré do Input (microfone) selecionado
    // (/headamp/NN/gain, -12..+60 dB). NUNCA altera o nível do ruído rosa.
    struct AutoGainResult
    {
        bool ok = false;
        double recommendedGainDb = 0.0;   // ganho do canal de medição (dB)
        bool clipped = false;
    };

    // Prepara o Auto-Gain na message thread (stopRequested=false, measuring=true)
    // ANTES de lançar a thread, para um cancelamento imediato não ser perdido.
    void beginAutoGain (double startGainDb = -12.0);

    // AutoGain BIDIRECIONAL em passos curtos (~5 s): converge o RMS de entrada
    // a ~-18 dBFS com deadband de histerese ±3 dB — sinal alto → DIMINUI,
    // baixo/sem sinal → AUMENTA, dentro da faixa → converge; CLIP → recuo
    // imediato + aborta. O ganho corrente fica em autoGainGainDb() para a UI
    // aplicar via OSC.
    AutoGainResult runAutoGain (double sampleRate, double seconds = 5.0);

    double autoGainGainDb() const { return autoGainDb_.load (std::memory_order_acquire); }
    bool autoGainClipped() const  { return autoGainClipped_.load (std::memory_order_acquire); }

    // ---------- Medição por saída ----------
    struct Measurement
    {
        juce::String outputName;
        int busIndex = -1;
        std::array<float, 31> measuredDb {};    // captado por banda (dBFS) — "Antes"
        std::array<float, 31> targetDb {};      // referência enviada por banda (dBFS)
        std::array<float, 31> correctionDb {};  // correção na faixa nativa [-15, +15] dB
        std::array<float, 31> capturedDb {};    // captado (dBFS) para o gráfico
        std::array<float, 31> sentDb {};        // ruído rosa enviado (dBFS) para o gráfico
        std::array<float, 31> beforeErrorDb {}; // resposta relativa antes (dB)
        std::array<float, 31> afterErrorDb {};  // resposta relativa estimada depois (dB)
        std::array<float, 31> afterDb {};       // nível estimado depois (dBFS)
        bool hasSent = false;
        bool hasCaptured = false;
        bool ok = false;
    };

    Measurement measureOutput (int outputIndex, double seconds = 8.0);

    // ---------- Status (lidos pela UI) ----------
    float rmsDb() const { return rmsDb_.load (std::memory_order_relaxed); }
    // Pico do último bloco analisado (dBFS) para o VU meter do Input; escrito
    // na thread de áudio em atomics (updateRmsAndClip), lido fora dela.
    float peakDb() const { return peakDb_.load (std::memory_order_relaxed); }
    // Clip do bloco mais recente (por bloco), consumido pela UI do VU meter.
    bool blockClipped() const { return blockClip_.load (std::memory_order_relaxed); }
    bool consumeBlockClip () { return blockClip_.exchange (false, std::memory_order_relaxed); }
    // Reinicia os medidores do VU (reabertura/nova captura).
    void resetVu()
    {
        peakDb_.store (-120.0f, std::memory_order_relaxed);
        blockClip_.store (false, std::memory_order_relaxed);
        clip_.store (false, std::memory_order_relaxed);
        rmsDb_.store (-120.0f, std::memory_order_relaxed);
        noClipSamples_ = 0;
    }
    bool clipped() const { return clip_.load (std::memory_order_relaxed); }
    float snrDb() const { return snrDb_; }
    bool xrun() const { return xrun_.load (std::memory_order_relaxed); }
    void noteXrun() { xrun_.store (true, std::memory_order_relaxed); }

    ProgressCallback onProgress;

private:
    AutoEqModel& model_;

    std::atomic<bool> measuring_ { false };
    std::atomic<bool> stopRequested_ { false };
    std::atomic<bool> autoGainPrepared_ { false };

    std::array<AutoEqBiquad, 31> bandFilters_ {};
    std::array<std::array<float, 2>, 31> bandState_ {};   // z1, z2 por banda
    std::array<float, 31> rtaLevels_ { -120.0f };
    double filterSampleRate_ = 0.0;
    bool filtersInitialized_ = false;

    // Últimos blocos captado (canal RTA) e de referência (ruído rosa enviado).
    // Pré-alocados; analyzeBlock/analyzeReferenceBlock só copiam conteúdo,
    // nunca alocam — seguros na thread de áudio. A FFT (pocketfft) roda na
    // thread de mensagens a partir destes buffers.
    static constexpr int kCaptureSize = 4096;
    std::array<float, (size_t) kCaptureSize> lastBlock_ {};
    std::array<float, (size_t) kCaptureSize> referenceBlock_ {};
    bool lastBlockFilled_ = false;
    bool referenceBlockFilled_ = false;

    std::array<float, 31> liveSentDb_ { -120.0f };
    std::array<float, 31> liveCapturedDb_ { -120.0f };

    std::atomic<float> rmsDb_ { -120.0f };
    std::atomic<float> peakDb_ { -120.0f };
    std::atomic<bool> blockClip_ { false };
    std::atomic<bool> clip_ { false };

    // Latch de clip com AUTO-LIMPEZA: ~1,5 s (72000 amostras @48k) sem clip por
    // bloco limpam o flag clip_ — sem isto, "Clip: SIM" persistia para sempre
    // após o primeiro evento (mesmo com o Auto-Gain já tendo reduzido o ganho),
    // invalidando a leitura. Tocado apenas em updateRmsAndClip/beginAutoGain/
    // resetVu — todos na message thread (analyzeBlock é chamado pelo Timer da
    // UI; a audio thread só escreve nos ring buffers lock-free).
    int noClipSamples_ = 0;
    static constexpr int kAutoEqClipClearSamples = 72000;   // ~1,5 s @ 48 kHz
    float snrDb_ = 0.0f;
    std::atomic<bool> xrun_ { false };

    // Ganho do canal de medição durante o Auto-Gain (lido pela UI via timer).
    std::atomic<double> autoGainDb_ { -12.0 };
    std::atomic<bool> autoGainClipped_ { false };

    void initFilters (double sampleRate);
    void updateRmsAndClip (const float* samples, int n);
};
