#include "AutoEqEngine.h"

// FFT pocketfft (header-only) para a análise espectral da medição (1/3 de oitava).
// O header de terceiro usa `p(0)` para ponteiro nulo (-Wzero-as-null-pointer-
// constant); suprimimos só no ponto de inclusão para manter o build limpo,
// sem alterar o código de terceiro.
#if defined(__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif
#include "pocketfft_hdronly.h"
#if defined(__clang__)
 #pragma clang diagnostic pop
#endif

#include <cmath>
#include <numeric>
#include <algorithm>
#include <vector>
#include <complex>

namespace
{
    // Conversão linear -> dBFS (mesma referência do juce::Decibels, sem dependência
    // do módulo audio_basics na camada pura do AutoEQ).
    float linearToDbfs (float linear, float floorDb = -120.0f)
    {
        return linear > 1.0e-7f ? 20.0f * std::log10 (linear) : floorDb;
    }

    // Biquad band-pass de terço de oitava (RBJ cookbook, constante peak gain):
    // alpha = sin(w0)/(2Q), Q = f0/bw. Equivalente ao makeBandPass do
    // InspectorMath do projeto, em float.
    AutoEqBiquad makeThirdOctaveBandPass (double sampleRate, double f0)
    {
        const double bw = f0 * 0.231;   // largura de banda de 1/3 de oitava
        const double w0 = juce::MathConstants<double>::twoPi * f0 / sampleRate;
        const double Q = f0 / bw;
        const double alpha = std::sin (w0) / (2.0 * Q);
        const double a0 = 1.0 + alpha;

        AutoEqBiquad f;
        f.b0 = (float) (alpha / a0);
        f.b1 = 0.0f;
        f.b2 = (float) (-alpha / a0);
        f.a1 = (float) ((-2.0 * std::cos (w0)) / a0);
        f.a2 = (float) ((1.0 - alpha) / a0);
        return f;
    }
}

AutoEqEngine::AutoEqEngine (AutoEqModel& model, PinkNoiseGenerator& noise)
    : model_ (model), noise_ (noise)
{
    rtaLevels_.fill (-120.0f);
}

void AutoEqEngine::stop()
{
    stopRequested_.store (true, std::memory_order_release);
    measuring_.store (false, std::memory_order_release);
}

void AutoEqEngine::initFilters (double sampleRate)
{
    if (sampleRate <= 0.0)
        return;

    for (int b = 0; b < 31; ++b)
        bandFilters_[(size_t) b] = makeThirdOctaveBandPass (sampleRate, kGeqFreqs[b]);

    filterSampleRate_ = sampleRate;
}

void AutoEqEngine::analyzeBlock (const float* samples, int n, double sampleRate)
{
    if (samples == nullptr || n <= 0)
        return;

    // (Re)inicializa os filtros se a taxa mudou. Zero alocação aqui.
    if (! filtersInitialized_ || std::abs (sampleRate - filterSampleRate_) > 1.0)
    {
        initFilters (sampleRate);
        filtersInitialized_ = true;
    }

    for (int b = 0; b < 31; ++b)
    {
        const auto& f = bandFilters_[(size_t) b];
        float z1 = bandState_[(size_t) b][0], z2 = bandState_[(size_t) b][1];
        double sumSq = 0.0;

        for (int i = 0; i < n; ++i)
        {
            const float x = samples[i];
            const float y = f.b0 * x + z1;
            z1 = f.b1 * x - f.a1 * y + z2;
            z2 = f.b2 * x - f.a2 * y;
            sumSq += (double) y * (double) y;
        }

        bandState_[(size_t) b][0] = z1;
        bandState_[(size_t) b][1] = z2;

        const float rms = std::sqrt ((float) (sumSq / (double) n));
        rtaLevels_[(size_t) b] = linearToDbfs (rms);
    }

    // Guarda uma cópia do bloco para a análise espectral posterior (message
    // thread): o buffer é pré-alocado, então isto não aloca na thread de áudio.
    const int copyN = juce::jmin (n, kCaptureSize);

    if (copyN > 0)
        std::copy (samples, samples + copyN, lastBlock_.begin());

    lastBlockFilled_ = copyN > 0;

    updateRmsAndClip (samples, n);
}

void AutoEqEngine::updateRmsAndClip (const float* samples, int n)
{
    double sumSq = 0.0;
    float peak = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        const float v = samples[i];
        sumSq += (double) v * (double) v;
        peak = juce::jmax (peak, std::abs (v));
    }

    const float rms = std::sqrt ((float) (sumSq / (double) n));
    rmsDb_ = linearToDbfs (rms);

    // Clip: pico >= -0.1 dBFS (0.99).
    if (peak >= 0.99f)
        clip_.store (true, std::memory_order_relaxed);

    // SNR aproximado: nível RMS acima do piso (-90 dBFS de referência).
    snrDb_ = rmsDb_ - (-90.0f);
}

void AutoEqEngine::beginAutoGain()
{
    stopRequested_.store (false, std::memory_order_release);
    clip_.store (false, std::memory_order_relaxed);
    autoGainPrepared_.store (true, std::memory_order_release);
    measuring_.store (true, std::memory_order_release);
}

AutoEqEngine::AutoGainResult AutoEqEngine::runAutoGain (double sampleRate, double seconds)
{
    (void) sampleRate;   // o nível do ruído é absoluto (0..1); a taxa só afeta o fade

    AutoGainResult result;
    result.ok = false;
    result.recommendedLevel = 0.0f;
    result.clipped = false;

    // Chamada direta (testes / sem beginAutoGain): inicializa o estado aqui.
    // Quando a janela chamou beginAutoGain() antes de lançar a thread, preserva
    // o stopRequested_ (um cancelamento imediato não pode ser sobrescrito).
    if (! autoGainPrepared_.exchange (false, std::memory_order_acq_rel))
    {
        stopRequested_.store (false, std::memory_order_release);
        measuring_.store (true, std::memory_order_release);
        clip_.store (false, std::memory_order_relaxed);
    }

    const int steps = 20;
    const double stepMs = juce::jmax (1.0, seconds * 1000.0 / (double) steps);
    float level = 0.01f;
    noise_.setLevel (level);

    for (int s = 0; s < steps; ++s)
    {
        if (stopRequested_.load (std::memory_order_acquire))
            break;

        // Passo curto de subida; aborto imediato em clip.
        if (clip_.load (std::memory_order_relaxed))
        {
            result.clipped = true;
            level = juce::jmax (0.0f, level - 0.05f);
            break;
        }

        level = juce::jmin (1.0f, level + 0.045f);
        noise_.setLevel (level);

        // Dorme em fatias curtas (5 ms) para que stop()/cancelar interrompa
        // o ciclo quase imediatamente, sem esperar o passo inteiro (~250 ms).
        int remainingMs = (int) stepMs;

        while (remainingMs > 0 && ! stopRequested_.load (std::memory_order_acquire))
        {
            const int slice = juce::jmin (remainingMs, 5);
            juce::Thread::sleep (slice);
            remainingMs -= slice;
        }

        if (stopRequested_.load (std::memory_order_acquire))
            break;

        if (onProgress)
            onProgress (2, (double) (s + 1) / (double) steps,
                        juce::String::fromUTF8 ("Auto-Gain: nível ")
                            + juce::String (linearToDbfs (level, -90.0f), 1) + " dB");
    }

    const bool stopped = stopRequested_.load (std::memory_order_acquire);
    result.ok = ! stopped;
    result.recommendedLevel = level;
    result.clipped = result.clipped || clip_.load (std::memory_order_relaxed);

    // Cancelado: não sobrescreve o nível do ruído (o desligamento já foi pedido).
    if (! stopped)
        noise_.setLevel (result.clipped ? juce::jmax (0.0f, level - 0.05f) : level);

    measuring_.store (false, std::memory_order_release);
    return result;
}

AutoEqEngine::Measurement AutoEqEngine::measureOutput (int outputIndex, double seconds)
{
    (void) seconds;   // a duração real da medição é controlada pela janela/fila

    Measurement m;
    m.ok = false;

    if (outputIndex < 0 || outputIndex >= model_.numOutputs())
        return m;

    const auto& out = model_.output (outputIndex);
    m.outputName = out.name;
    m.busIndex = out.busIndex;

    // Análise espectral (pocketfft) do último bloco captado do canal RTA
    // (preenchido por analyzeBlock a partir de Player::copyRtaSamples).
    // A energia de cada banda de 1/3 de oitava é normalizada pela energia
    // total e ancorada no RMS geral do bloco — escala dBFS correta. Sem
    // captura, cai nos níveis dos filtros biquad (rtaLevels_).
    constexpr int fftSize = 4096;
    std::vector<float> in ((size_t) fftSize, 0.0f);
    std::vector<std::complex<float>> spec ((size_t) (fftSize / 2 + 1));
    std::array<double, 31> bandEnergy {};
    double totalEnergy = 0.0;
    double blockSumSq = 0.0;

    if (lastBlockFilled_)
    {
        // Janela de Hann + cópia do bloco captado.
        const int copyN = juce::jmin ((int) lastBlock_.size(), fftSize);

        for (int i = 0; i < copyN; ++i)
        {
            const double hann = 0.5 * (1.0 - std::cos (2.0 * juce::MathConstants<double>::pi
                                                       * (double) i / (double) (copyN - 1)));
            in[(size_t) i] = lastBlock_[(size_t) i] * (float) hann;
            blockSumSq += (double) lastBlock_[(size_t) i] * (double) lastBlock_[(size_t) i];
        }

        pocketfft::shape_t shape = { (size_t) fftSize };
        pocketfft::stride_t strideIn = { sizeof(float) };
        pocketfft::stride_t strideOut = { sizeof(std::complex<float>) };
        pocketfft::r2c (shape, strideIn, strideOut, 0, true, in.data(), spec.data(), 1.0f);

        // Energia por banda (bins entre f_lo e f_hi de cada 1/3 de oitava).
        const double sr = filterSampleRate_ > 0.0 ? filterSampleRate_ : 48000.0;
        const double df = sr / (double) fftSize;

        for (int b = 0; b < 31; ++b)
        {
            const double f0 = kGeqFreqs[b];
            const double fLo = f0 / std::pow (2.0, 1.0 / 6.0);
            const double fHi = f0 * std::pow (2.0, 1.0 / 6.0);
            const int kLo = juce::jlimit (0, fftSize / 2, (int) (fLo / df));
            const int kHi = juce::jlimit (kLo, fftSize / 2, (int) (fHi / df));

            double sumSq = 0.0;
            for (int k = kLo; k <= kHi; ++k)
                sumSq += std::norm (spec[(size_t) k]);

            bandEnergy[(size_t) b] = sumSq;
            totalEnergy += sumSq;
        }
    }

    const float overallRmsDb = lastBlockFilled_
        ? linearToDbfs (std::sqrt ((float) (blockSumSq / (double) fftSize)))
        : -120.0f;

    for (int b = 0; b < 31; ++b)
    {
        if (lastBlockFilled_ && totalEnergy > 0.0)
        {
            // Nível da banda = RMS geral + energia relativa da banda.
            m.measuredDb[(size_t) b] = (float) (overallRmsDb
                                                + 10.0 * std::log10 (bandEnergy[(size_t) b] / totalEnergy));
        }
        else
        {
            // Sem captura espectral: usa os níveis dos filtros biquad.
            m.measuredDb[(size_t) b] = rtaLevels_[(size_t) b];
        }

        // Curva alvo: rosa (energia igual por banda de 1/3 de oitava → alvo
        // plano; -20 dBFS de referência de operação).
        m.targetDb[(size_t) b] = -20.0f;

        // Correção limitada a ±15 dB.
        m.correctionDb[(size_t) b] = juce::jlimit (-15.0f, 15.0f,
                                                   m.targetDb[(size_t) b] - m.measuredDb[(size_t) b]);
    }

    m.ok = true;

    if (onProgress)
        onProgress (3, 1.0, juce::String::fromUTF8 ("Medição concluída: ") + m.outputName);

    return m;
}
