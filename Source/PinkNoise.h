#pragma once

#include <juce_core/juce_core.h>
#include <atomic>

// ============================================================================
// Gerador de ruído rosa (Paul Kellet) — lock-free e zero-alocação, seguro para
// a thread de áudio.
// Implementação clássica de três polos (z1, z2, z3) sobre fonte branca uniforme.
// Fade-in/out linear aplicado por amostra (a thread de mensagens só escreve os
// alvos atômicos antes de iniciar; a thread de áudio nunca bloqueia).
// ============================================================================

class PinkNoiseGenerator
{
public:
    PinkNoiseGenerator();

    // Próxima amostra de ruído rosa. Chamar na thread de áudio.
    // Aplica o fade linear corrente (se houver) e multiplica pelo nível.
    float nextSample();

    void setLevel (float level)   { level_.store (level, std::memory_order_relaxed); }
    float level() const           { return level_.load (std::memory_order_relaxed); }

    // Fade-in / fade-out lineares em segundos (message thread). A taxa é
    // calculada a partir da taxa de amostragem informada; 0 usa 48 kHz.
    void startFadeIn  (double seconds, double sampleRate = 48000.0);
    void startFadeOut (double seconds, double sampleRate = 48000.0);

    // True enquanto há fade em andamento.
    bool isFading() const { return fading_.load (std::memory_order_relaxed); }

    // Panic mute: silencia imediatamente (queda de OSC / erro).
    void panicMute();

    // Reinicia o gerador (polos zerados, sem fade, nível preservado).
    void reset();

private:
    juce::Random rng;
    std::atomic<float> level_ { 0.0f };

    // Estado do fade (escrito na message thread, lido/decrementado na audio thread).
    std::atomic<float> fadeStep_ { 0.0f };    // delta de nível por amostra
    std::atomic<float> fadeLevel_ { 0.0f };   // nível corrente do fade
    std::atomic<bool>  fading_   { false };

    float z1_ = 0.0f, z2_ = 0.0f, z3_ = 0.0f;
};
