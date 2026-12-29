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
    : model_ (model)
{
    // O Auto-Gain atua exclusivamente no ganho do canal de medição (via UI/OSC);
    // o nível do ruído rosa é controle manual separado e nunca é alterado aqui.
    (void) noise;

    rtaLevels_.fill (kAutoEqFloorDb);
    liveSentDb_.fill (kAutoEqFloorDb);
    liveCapturedDb_.fill (kAutoEqFloorDb);
    lastBlock_.fill (0.0f);
    referenceBlock_.fill (0.0f);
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
    {
        std::copy (samples, samples + copyN, lastBlock_.begin());

        if (copyN < kCaptureSize)
            std::fill (lastBlock_.begin() + copyN, lastBlock_.end(), 0.0f);
    }

    lastBlockFilled_ = copyN > 0;

    updateRmsAndClip (samples, n);
}

void AutoEqEngine::analyzeReferenceBlock (const float* samples, int n, double sampleRate)
{
    (void) sampleRate;   // a taxa usada na FFT é a mesma do filtro (48 kHz padrão)

    if (samples == nullptr || n <= 0)
        return;

    const int copyN = juce::jmin (n, kCaptureSize);

    std::copy (samples, samples + copyN, referenceBlock_.begin());

    if (copyN < kCaptureSize)
        std::fill (referenceBlock_.begin() + copyN, referenceBlock_.end(), 0.0f);

    referenceBlockFilled_ = true;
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
    rmsDb_.store (linearToDbfs (rms), std::memory_order_relaxed);

    // Pico do bloco para o VU meter (pico/hold) e clip por bloco para a UI.
    peakDb_.store (linearToDbfs (peak), std::memory_order_relaxed);

    // Clip: pico >= -0.1 dBFS (0.99). O latch clip_ tem AUTO-LIMPEZA: ~1,5 s
    // (72000 amostras @48k) sem clip por bloco limpam o flag — sem isto,
    // "Clip: SIM" persistia para sempre após o primeiro evento (mesmo com o
    // ganho do Input já reduzido pelo Auto-Gain), invalidando a leitura.
    const bool blockClip = peak >= 0.99f;
    blockClip_.store (blockClip, std::memory_order_relaxed);

    if (blockClip)
    {
        clip_.store (true, std::memory_order_relaxed);
        noClipSamples_ = 0;
    }
    else
    {
        noClipSamples_ += n;

        if (noClipSamples_ >= kAutoEqClipClearSamples)
            clip_.store (false, std::memory_order_relaxed);
    }

    // SNR aproximado: nível RMS acima do piso (-90 dBFS de referência).
    snrDb_ = linearToDbfs (rms) - (-90.0f);
}

void AutoEqEngine::beginAutoGain (double startGainDb)
{
    // O alvo do Auto-Gain é o GANHO DO CANAL DE MEDIÇÃO (pré), não o ruído.
    const double start = autoEqClampMeasurementGainDb (startGainDb);
    autoGainDb_.store (start, std::memory_order_release);
    autoGainClipped_.store (false, std::memory_order_release);
    stopRequested_.store (false, std::memory_order_release);
    clip_.store (false, std::memory_order_relaxed);
    noClipSamples_ = 0;
    autoGainPrepared_.store (true, std::memory_order_release);
    measuring_.store (true, std::memory_order_release);
}

AutoEqEngine::AutoGainResult AutoEqEngine::runAutoGain (double sampleRate, double seconds)
{
    (void) sampleRate;   // os passos são em dB do pré; a taxa não altera o alvo

    AutoGainResult result;
    result.ok = false;
    result.clipped = false;

    // Chamada direta (testes / sem beginAutoGain): inicializa o estado aqui.
    // Quando a janela chamou beginAutoGain() antes de lançar a thread, preserva
    // o stopRequested_ (um cancelamento imediato não pode ser sobrescrito) e o
    // ganho inicial informado.
    if (! autoGainPrepared_.exchange (false, std::memory_order_acq_rel))
    {
        autoGainClipped_.store (false, std::memory_order_release);
        autoGainDb_.store (autoEqClampMeasurementGainDb (autoGainDb_.load (std::memory_order_acquire)),
                           std::memory_order_release);
        stopRequested_.store (false, std::memory_order_release);
        measuring_.store (true, std::memory_order_release);
        clip_.store (false, std::memory_order_relaxed);
    }

    const double minDb = autoEqMeasurementGainMinDb();   // -12 dB (limite do pré)
    const double maxDb = autoEqMeasurementGainMaxDb();   // +60 dB (limite do pré)
    const int steps = 20;
    const double stepDb = (maxDb - minDb) / (double) steps;   // 3,6 dB por passo
    const double stepMs = juce::jmax (1.0, seconds * 1000.0 / (double) steps);
    double gainDb = autoEqClampMeasurementGainDb (autoGainDb_.load (std::memory_order_acquire));
    bool clippedAbort = false;

    // ---- AutoGain BIDIRECIONAL ----
    // Converge o RMS de entrada a ~-18 dBFS com uma faixa de histerese (deadband)
    // de ±3 dB (evita oscilação): SINAL ALTO (acima da faixa) ou CLIP → DIMINUI o
    // ganho; SINAL BAIXO (abaixo da faixa) ou sem sinal → AUMENTA; DENTRO da
    // faixa → converge (para). Roda em thread própria (autoGainThread_), lendo só
    // atomics (rmsDb_/clip_) escritos pela thread de áudio — ZERO I/O, rede, lock
    // ou alocação na thread de áudio. O ganho alvo (autoGainDb_) é aplicado via
    // OSC pela message thread (updateAutoGainProgress), nunca aqui.
    constexpr float kTargetRmsDb = -18.0f;   // alvo de captação (RMS dBFS)
    constexpr float kDeadbandDb  =  3.0f;    // histerese: converge em [-21, -15]

    for (int s = 0; s < steps && ! clippedAbort; ++s)
    {
        if (stopRequested_.load (std::memory_order_acquire))
            break;

        // CLIP: DIMINUI imediatamente e para (nunca empurra o pré para o clip).
        if (clip_.load (std::memory_order_relaxed))
        {
            clippedAbort = true;
            gainDb = juce::jmax (minDb, gainDb - stepDb);
            autoGainDb_.store (gainDb, std::memory_order_release);
            break;
        }

        const float captured = rmsDb_.load (std::memory_order_relaxed);

        if (captured > kTargetRmsDb + kDeadbandDb)
        {
            // Sinal ALTO (acima da faixa): DIMINUI o ganho (bidirecional).
            if (gainDb <= minDb + 0.001)
                break;   // já está no mínimo do pré e ainda está alto
            gainDb = juce::jmax (minDb, gainDb - stepDb);
        }
        else if (captured < kTargetRmsDb - kDeadbandDb)
        {
            // Sinal BAIXO (abaixo da faixa) ou SEM SINAL (<= -90): AUMENTA o ganho.
            if (gainDb >= maxDb - 0.001)
                break;   // já está no máximo do pré e ainda está baixo/sem sinal
            gainDb = juce::jmin (maxDb, gainDb + stepDb);
        }
        else
        {
            // DENTRO da faixa de histerese: convergiu, para de ajustar.
            break;
        }

        autoGainDb_.store (gainDb, std::memory_order_release);

        // Dorme em fatias curtas (5 ms) para que stop()/cancelar interrompa o
        // ciclo quase imediatamente e o sinal estabilize antes da próxima leitura.
        // O clip é verificado em cada fatia (redução imediata).
        int remainingMs = (int) stepMs;

        while (remainingMs > 0 && ! stopRequested_.load (std::memory_order_acquire))
        {
            if (clip_.load (std::memory_order_relaxed))
            {
                clippedAbort = true;
                gainDb = juce::jmax (minDb, gainDb - stepDb);
                autoGainDb_.store (gainDb, std::memory_order_release);
                break;
            }

            const int slice = juce::jmin (remainingMs, 5);
            juce::Thread::sleep (slice);
            remainingMs -= slice;
        }

        if (stopRequested_.load (std::memory_order_acquire))
            break;

        if (! clippedAbort && onProgress)
            onProgress (2, (double) (s + 1) / (double) steps,
                        juce::String::fromUTF8 ("Auto-Gain (ganho do Input): ")
                            + juce::String (gainDb, 1) + " dB");
    }

    const bool stopped = stopRequested_.load (std::memory_order_acquire);

    // Nota: o nível do ruído rosa NUNCA é alterado aqui (controle separado).
    result.ok = ! stopped;
    result.clipped = clippedAbort || (clip_.load (std::memory_order_relaxed) && ! stopped);
    result.recommendedGainDb = autoGainDb_.load (std::memory_order_acquire);
    autoGainClipped_.store (result.clipped, std::memory_order_release);

    measuring_.store (false, std::memory_order_release);
    return result;
}

std::array<float, 31> AutoEqEngine::computeThirdOctaveBands (const float* samples, int n,
                                                             double sampleRate)
{
    std::array<float, 31> out;
    out.fill (kAutoEqFloorDb);

    if (samples == nullptr || n <= 0 || sampleRate <= 0.0)
        return out;

    constexpr int fftSize = 4096;
    const int copyN = juce::jmin (n, fftSize);

    if (copyN <= 0)
        return out;

    std::vector<float> in ((size_t) fftSize, 0.0f);
    double sumW2 = 0.0;

    for (int i = 0; i < copyN; ++i)
    {
        const float w = copyN > 1
            ? (float) (0.5 * (1.0 - std::cos (2.0 * juce::MathConstants<double>::pi
                                               * (double) i / (double) (copyN - 1))))
            : 1.0f;
        in[(size_t) i] = samples[i] * w;
        sumW2 += (double) w * (double) w;
    }

    if (sumW2 <= 1.0e-12)
        return out;

    std::vector<std::complex<float>> spec ((size_t) (fftSize / 2 + 1));

    pocketfft::shape_t shape = { (size_t) fftSize };
    pocketfft::stride_t strideIn = { sizeof(float) };
    pocketfft::stride_t strideOut = { sizeof(std::complex<float>) };
    pocketfft::r2c (shape, strideIn, strideOut, 0, true, in.data(), spec.data(), 1.0f);

    // Normalização de Parseval para janela de Hann: potência média por bin
    // (espectro unilateral). Para uma senoide de amplitude A, a soma das
    // bandas converge para A²/2 (mean square), então 10log10 dá dBFS.
    const double norm = 2.0 / ((double) fftSize * sumW2);
    const double df = sampleRate / (double) fftSize;
    constexpr int kMaxBin = fftSize / 2;

    for (int b = 0; b < 31; ++b)
    {
        const double f0 = kGeqFreqs[b];
        const double fLo = f0 / std::pow (2.0, 1.0 / 6.0);
        const double fHi = f0 * std::pow (2.0, 1.0 / 6.0);
        const int kLo = juce::jlimit (1, kMaxBin, (int) std::ceil (fLo / df));
        const int kHi = juce::jlimit (kLo, kMaxBin, (int) std::floor (fHi / df));

        double sum = 0.0;

        if ((double) kLo * df > fHi || (double) kHi * df < fLo)
        {
            // Banda estreita em baixa frequência sem centro de bin dentro dela:
            // usa o bin mais próximo de f0.
            const int k = juce::jlimit (1, kMaxBin, (int) std::lround (f0 / df));
            sum = (double) std::norm (spec[(size_t) k]);
        }
        else
        {
            for (int k = kLo; k <= kHi; ++k)
            {
                const double w = (k == kMaxBin) ? 0.5 : 1.0;
                sum += w * (double) std::norm (spec[(size_t) k]);
            }
        }

        const double power = sum * norm;

        if (power > 1.0e-24)
            out[(size_t) b] = juce::jmax (kAutoEqFloorDb, (float) (10.0 * std::log10 (power)));
    }

    return out;
}

bool AutoEqEngine::updateLiveSpectrum()
{
    const double sr = filterSampleRate_ > 0.0 ? filterSampleRate_ : 48000.0;
    bool updated = false;

    if (lastBlockFilled_)
    {
        liveCapturedDb_ = computeThirdOctaveBands (lastBlock_.data(), kCaptureSize, sr);
        updated = true;
    }

    if (referenceBlockFilled_)
    {
        liveSentDb_ = computeThirdOctaveBands (referenceBlock_.data(), kCaptureSize, sr);
        updated = true;
    }

    return updated;
}

AutoEqCurveCorrection autoEqComputeCorrection (const std::array<float, 31>& sentDb,
                                               const std::array<float, 31>& capturedDb,
                                               float maxBoostDb)
{
    AutoEqCurveCorrection c;

    // Limite de reforço ativo (faixa física completa do GEQ da mesa: -15..+15 dB;
    // padrão +15 dB — sem trava artificial em +3 dB).
    const float boostLimit = juce::jlimit (0.0f, 15.0f, maxBoostDb);

    // Médias das bandas válidas (acima do piso) para comparar FORMA espectral,
    // não volume absoluto (o ganho do pré/microfone varia por sessão).
    double sumSent = 0.0, sumCaptured = 0.0;
    int nSent = 0, nCaptured = 0;

    for (int b = 0; b < 31; ++b)
    {
        if (sentDb[(size_t) b] > kAutoEqFloorDb + 1.0f)
        {
            sumSent += (double) sentDb[(size_t) b];
            ++nSent;
        }

        if (capturedDb[(size_t) b] > kAutoEqFloorDb + 1.0f)
        {
            sumCaptured += (double) capturedDb[(size_t) b];
            ++nCaptured;
        }
    }

    c.hasSent = nSent > 0;
    c.hasCaptured = nCaptured > 0;

    const float meanSent = c.hasSent ? (float) (sumSent / (double) nSent) : 0.0f;
    const float meanCaptured = c.hasCaptured ? (float) (sumCaptured / (double) nCaptured) : 0.0f;

    for (int b = 0; b < 31; ++b)
    {
        const float captured = capturedDb[(size_t) b];
        const float sent = sentDb[(size_t) b];

        const float targetShape = (c.hasSent && sent > kAutoEqFloorDb + 1.0f)
            ? (sent - meanSent) : 0.0f;

        // Desvio MEDIDO em relação ao alvo ("Antes"): positivo = captado mais
        // quente que o alvo naquela banda (a sala ressoa ali → o GEQ deve CORTAR).
        float deviation = 0.0f;

        if (c.hasCaptured)
        {
            // Banda no piso (sem sinal captado) exige reforço máximo: desvio
            // grande o bastante para saturar no clamp de boost (até +15 dB).
            const float capturedShape = captured > kAutoEqFloorDb + 1.0f
                ? (captured - meanCaptured) : -60.0f;
            deviation = capturedShape - targetShape;
        }

        // Ganho de GEQ = alvo - medido (= -desvio), clampeado à faixa física
        // completa (-15 dB de corte / reforço até boostLimit, padrão +15 dB).
        // ESTA é a correção gravada na mesa: pico → ganho negativo (corte);
        // vale → ganho positivo (reforço limitado a boostLimit). Equivale a
        // correctionDb = targetDb - measuredDb.
        const float correction = juce::jlimit (-kAutoEqMaxCutDb, boostLimit, -deviation);

        c.beforeErrorDb[(size_t) b] = deviation;               // Antes  = desvio medido
        c.correctionDb[(size_t) b] = correction;               // Correção = alvo - medido
        c.afterErrorDb[(size_t) b] =                           // Depois = Antes + Correção (residual ≈ 0)
            juce::jlimit (-60.0f, 60.0f, deviation + correction);

        // Nível absoluto estimado depois da correção.
        const float after = captured + correction;
        c.afterDb[(size_t) b] = juce::jmax (kAutoEqFloorDb, after);
    }

    return c;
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

    // Curvas reais de 1/3 de oitava via pocketfft (blocos captado e de
    // referência preenchidos pelo timer a partir dos ring buffers do Player).
    updateLiveSpectrum();

    m.hasSent = referenceBlockFilled_;
    m.hasCaptured = lastBlockFilled_;

    std::array<float, 31> sent {};      // referência (ruído rosa enviado)
    std::array<float, 31> captured {};  // microfone (canal RTA)

    if (m.hasSent)
        sent = liveSentDb_;
    else
        sent.fill (-20.0f);             // fallback: alvo plano de operação

    if (m.hasCaptured)
        captured = liveCapturedDb_;
    else
    {
        // Sem bloco capturado: usa os níveis dos filtros biquad.
        for (int b = 0; b < 31; ++b)
            captured[(size_t) b] = rtaLevels_[(size_t) b];
    }

    // Limite de reforço ativo (AutoEqModel::maxBoostDb(); padrão = faixa nativa
    // +15 dB, teto físico OSC). O corte é fixo em -15 dB.
    const auto corr = autoEqComputeCorrection (m.hasSent ? sent : std::array<float, 31>{},
                                               captured,
                                               (float) model_.maxBoostDb());

    for (int b = 0; b < 31; ++b)
    {
        m.sentDb[(size_t) b] = sent[(size_t) b];
        m.capturedDb[(size_t) b] = captured[(size_t) b];
        m.measuredDb[(size_t) b] = captured[(size_t) b];
        m.targetDb[(size_t) b] = m.hasSent ? sent[(size_t) b] : -20.0f;
        m.correctionDb[(size_t) b] = corr.correctionDb[(size_t) b];
        m.beforeErrorDb[(size_t) b] = corr.beforeErrorDb[(size_t) b];
        m.afterErrorDb[(size_t) b] = corr.afterErrorDb[(size_t) b];
        m.afterDb[(size_t) b] = corr.afterDb[(size_t) b];
    }

    m.ok = true;

    if (onProgress)
        onProgress (3, 1.0, juce::String::fromUTF8 ("Medição concluída: ") + m.outputName);

    return m;
}
