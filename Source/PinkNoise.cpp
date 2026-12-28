#include "PinkNoise.h"

#include <cmath>

PinkNoiseGenerator::PinkNoiseGenerator()
{
    // Seed fixo para reprodutibilidade em testes.
    rng.setSeed (12345);
}

float PinkNoiseGenerator::nextSample()
{
    // Reset de polos pedido pela message thread (panicMute/reset): executado
    // aqui, na audio thread, sem corrida de dados.
    if (resetFilters_.exchange (false, std::memory_order_acq_rel))
        z1_ = z2_ = z3_ = 0.0f;

    const bool enabled = enabled_.load (std::memory_order_acquire);
    const bool fading  = fading_.load (std::memory_order_acquire);

    // Desligado e sem fade: não gera, não escreve, devolve silêncio exato.
    if (! enabled && ! fading)
        return 0.0f;

    float g = gain_.load (std::memory_order_relaxed);

    if (fading)
    {
        const float step = step_.load (std::memory_order_relaxed);
        const float target = target_.load (std::memory_order_relaxed);

        g += step;

        const bool done = (target <= 0.0f) ? (g <= kSilenceThreshold)
                                           : (g >= target);

        if (done)
        {
            // Fim do fade: no fade-out força ganho 0.0f e para completamente.
            g = (target <= 0.0f) ? 0.0f : target;
            gain_.store (g, std::memory_order_relaxed);
            fading_.store (false, std::memory_order_release);

            if (g <= 0.0f)
            {
                enabled_.store (false, std::memory_order_release);
                return 0.0f;
            }
        }
        else
        {
            gain_.store (g, std::memory_order_relaxed);
        }
    }

    // Garantia: desligado com envelope no piso não gera mais nada.
    if (! enabled_.load (std::memory_order_acquire) && g <= kSilenceThreshold)
    {
        gain_.store (0.0f, std::memory_order_relaxed);
        enabled_.store (false, std::memory_order_release);
        fading_.store (false, std::memory_order_release);
        return 0.0f;
    }

    if (g <= 0.0f)
        return 0.0f;

    // Fonte branca uniforme em [-1, 1].
    const float white = (float) rng.nextInt (0x7fffffff) / (float) 0x7fffffff * 2.0f - 1.0f;

    // Filtro de ruído rosa de Paul Kellet (três polos).
    z1_ = 0.99765f * z1_ + white * 0.99555f;
    z2_ = 0.96300f * z2_ + white * 0.98885f;
    z3_ = 0.57000f * z3_ + white * 0.96328f;

    float pink = z1_ + z2_ + z3_ + white * 0.05359f;
    pink *= 0.3f;   // normalização grosseira para a faixa ±1

    return pink * level_.load (std::memory_order_relaxed) * g;
}

void PinkNoiseGenerator::setEnabled (bool enabled, double fadeSeconds, double sampleRate)
{
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    const float current = juce::jlimit (0.0f, 1.0f, gain_.load (std::memory_order_relaxed));
    const float target = enabled ? 1.0f : 0.0f;

    if (fadeSeconds <= 0.0 || std::abs (target - current) <= kSilenceThreshold)
    {
        // Sem fade: aplica imediatamente.
        const float g = (target <= 0.0f || ! enabled) ? 0.0f : 1.0f;
        step_.store (0.0f, std::memory_order_relaxed);
        target_.store (g, std::memory_order_relaxed);
        gain_.store (g, std::memory_order_relaxed);
        fading_.store (false, std::memory_order_release);
        enabled_.store (enabled && g > 0.0f, std::memory_order_release);
        return;
    }

    const double n = juce::jmax (1.0, fadeSeconds * sr);

    target_.store (target, std::memory_order_relaxed);
    step_.store ((float) (((double) target - (double) current) / n), std::memory_order_relaxed);
    // fading_ é publicado antes de enabled_ no desligamento para a audio
    // thread nunca observar (enabled=false, fading=false) no meio do fade.
    fading_.store (true, std::memory_order_release);
    enabled_.store (enabled, std::memory_order_release);
}

void PinkNoiseGenerator::start (double fadeSeconds, double sampleRate)
{
    setEnabled (true, fadeSeconds, sampleRate);
}

void PinkNoiseGenerator::stop (double fadeSeconds, double sampleRate)
{
    setEnabled (false, fadeSeconds, sampleRate);
}

void PinkNoiseGenerator::startFadeIn (double seconds, double sampleRate)
{
    setEnabled (true, seconds, sampleRate);
}

void PinkNoiseGenerator::startFadeOut (double seconds, double sampleRate)
{
    setEnabled (false, seconds, sampleRate);
}

void PinkNoiseGenerator::panicMute()
{
    // Silêncio imediato no mesmo bloco: zera envelope, desabilita e limpa o
    // nível. Os polos são zerados pela audio thread via resetFilters_.
    enabled_.store (false, std::memory_order_release);
    fading_.store (false, std::memory_order_release);
    gain_.store (0.0f, std::memory_order_relaxed);
    step_.store (0.0f, std::memory_order_relaxed);
    target_.store (0.0f, std::memory_order_relaxed);
    level_.store (0.0f, std::memory_order_relaxed);
    resetFilters_.store (true, std::memory_order_release);
}

void PinkNoiseGenerator::reset()
{
    enabled_.store (false, std::memory_order_release);
    fading_.store (false, std::memory_order_release);
    gain_.store (0.0f, std::memory_order_relaxed);
    step_.store (0.0f, std::memory_order_relaxed);
    target_.store (0.0f, std::memory_order_relaxed);
    resetFilters_.store (true, std::memory_order_release);
}

bool autoEqCloseButtonSilence (PinkNoiseGenerator& noise)
{
    noise.panicMute();
    return ! noise.isActive();
}
