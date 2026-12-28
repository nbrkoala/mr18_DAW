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

class AutoEqEngine
{
public:
    using ProgressCallback = std::function<void (int stage, double progress, const juce::String& status)>;

    AutoEqEngine (AutoEqModel& model, PinkNoiseGenerator& noise);

    // ---------- Controle ----------
    bool isMeasuring() const { return measuring_.load (std::memory_order_acquire); }
    void stop();   // pede parada limpa (chamado da thread de mensagens)

    // ---------- RTA ----------
    // Analisa um bloco de amostras (thread de áudio) e atualiza os níveis RMS
    // (dBFS) das 31 bandas de 1/3 de oitava. Zero alocação.
    void analyzeBlock (const float* samples, int n, double sampleRate);

    // Níveis atuais das 31 bandas (dBFS), lidos pela UI.
    const std::array<float, 31>& rtaLevels() const { return rtaLevels_; }

    // ---------- Auto-Gain (~5 s) ----------
    struct AutoGainResult
    {
        bool ok = false;
        float recommendedLevel = 0.0f;   // nível do ruído rosa (0..1)
        bool clipped = false;
    };

    // Prepara o Auto-Gain na message thread (stopRequested=false, measuring=true)
    // ANTES de lançar a thread, para um cancelamento imediato não ser perdido.
    void beginAutoGain();

    // Sobe o nível do ruído rosa em passos curtos até ~5 s ou clip; aborta em clip.
    AutoGainResult runAutoGain (double sampleRate, double seconds = 5.0);

    // ---------- Medição por saída ----------
    struct Measurement
    {
        juce::String outputName;
        int busIndex = -1;
        std::array<float, 31> measuredDb {};    // níveis medidos por banda
        std::array<float, 31> targetDb {};      // curva alvo (rosa) por banda
        std::array<float, 31> correctionDb {};  // correção = alvo - medido (limitada ±15 dB)
        bool ok = false;
    };

    Measurement measureOutput (int outputIndex, double seconds = 8.0);

    // ---------- Status (lidos pela UI) ----------
    float rmsDb() const { return rmsDb_; }
    bool clipped() const { return clip_.load (std::memory_order_relaxed); }
    float snrDb() const { return snrDb_; }
    bool xrun() const { return xrun_.load (std::memory_order_relaxed); }
    void noteXrun() { xrun_.store (true, std::memory_order_relaxed); }

    ProgressCallback onProgress;

private:
    AutoEqModel& model_;
    PinkNoiseGenerator& noise_;

    std::atomic<bool> measuring_ { false };
    std::atomic<bool> stopRequested_ { false };
    std::atomic<bool> autoGainPrepared_ { false };

    std::array<AutoEqBiquad, 31> bandFilters_ {};
    std::array<std::array<float, 2>, 31> bandState_ {};   // z1, z2 por banda
    std::array<float, 31> rtaLevels_ { -120.0f };
    double filterSampleRate_ = 0.0;
    bool filtersInitialized_ = false;

    // Último bloco captado do canal RTA (pré-alocado: analyzeBlock só escreve
    // conteúdo, nunca aloca — seguro na thread de áudio). Usado pela análise
    // espectral (pocketfft) na thread de mensagens.
    static constexpr int kCaptureSize = 4096;
    std::vector<float> lastBlock_ { std::vector<float> ((size_t) kCaptureSize, 0.0f) };
    bool lastBlockFilled_ = false;

    float rmsDb_ = -120.0f;
    std::atomic<bool> clip_ { false };
    float snrDb_ = 0.0f;
    std::atomic<bool> xrun_ { false };

    void initFilters (double sampleRate);
    void updateRmsAndClip (const float* samples, int n);
};
