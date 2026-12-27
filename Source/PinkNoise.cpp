#include "PinkNoise.h"

#include <cmath>

PinkNoiseGenerator::PinkNoiseGenerator()
{
    // Seed fixo para reprodutibilidade em testes.
    rng.setSeed (12345);
}

float PinkNoiseGenerator::nextSample()
{
    // Fonte branca uniforme em [-1, 1].
    const float white = (float) rng.nextInt (0x7fffffff) / (float) 0x7fffffff * 2.0f - 1.0f;

    // Filtro de ruído rosa de Paul Kellet (três polos).
    z1_ = 0.99765f * z1_ + white * 0.99555f;
    z2_ = 0.96300f * z2_ + white * 0.98885f;
    z3_ = 0.57000f * z3_ + white * 0.96328f;

    float pink = z1_ + z2_ + z3_ + white * 0.05359f;
    pink *= 0.3f;   // normalização grosseira para a faixa ±1

    // Fade linear por amostra (sem branching caro: só quando há fade).
    if (fading_.load (std::memory_order_relaxed))
    {
        float fl = fadeLevel_.load (std::memory_order_relaxed) + fadeStep_.load (std::memory_order_relaxed);

        if ((fadeStep_.load (std::memory_order_relaxed) > 0.0f && fl >= 1.0f)
             || (fadeStep_.load (std::memory_order_relaxed) <= 0.0f && fl <= 0.0f))
        {
            fl = fadeStep_.load (std::memory_order_relaxed) > 0.0f ? 1.0f : 0.0f;
            fading_.store (false, std::memory_order_relaxed);
        }

        fadeLevel_.store (fl, std::memory_order_relaxed);
        pink *= fl;
    }

    return pink * level_.load (std::memory_order_relaxed);
}

void PinkNoiseGenerator::startFadeIn (double seconds, double sampleRate)
{
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double n = juce::jmax (1.0, seconds * sr);
    const double start = fadeLevel_.load (std::memory_order_relaxed);
    const double target = 1.0;

    fadeLevel_.store ((float) start, std::memory_order_relaxed);
    fadeStep_.store ((float) ((target - start) / n), std::memory_order_relaxed);
    fading_.store (true, std::memory_order_relaxed);
}

void PinkNoiseGenerator::startFadeOut (double seconds, double sampleRate)
{
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double n = juce::jmax (1.0, seconds * sr);
    const double start = level_.load (std::memory_order_relaxed);
    const double target = 0.0;

    // Fade de saída: começa do nível corrente e vai a zero em `seconds`.
    fadeLevel_.store ((float) (start > 0.0 ? 1.0 : 0.0), std::memory_order_relaxed);
    fadeStep_.store ((float) ((target - (start > 0.0 ? 1.0 : 0.0)) / n), std::memory_order_relaxed);
    fading_.store (true, std::memory_order_relaxed);
}

void PinkNoiseGenerator::panicMute()
{
    level_.store (0.0f, std::memory_order_relaxed);
    fading_.store (false, std::memory_order_relaxed);
    fadeLevel_.store (0.0f, std::memory_order_relaxed);
    z1_ = 0.0f; z2_ = 0.0f; z3_ = 0.0f;
}

void PinkNoiseGenerator::reset()
{
    fading_.store (false, std::memory_order_relaxed);
    fadeLevel_.store (0.0f, std::memory_order_relaxed);
    z1_ = 0.0f; z2_ = 0.0f; z3_ = 0.0f;
}
