#pragma once

#include <juce_core/juce_core.h>
#include <atomic>

// ============================================================================
// Gerador de ruído rosa (Paul Kellet) — lock-free e zero-alocação, seguro para
// a thread de áudio.
// Implementação clássica de três polos (z1, z2, z3) sobre fonte branca uniforme.
// Fade-in/out linear aplicado por amostra (a thread de mensagens só escreve os
// alvos atômicos antes de iniciar; a thread de áudio nunca bloqueia).
//
// Estado: começa desligado. setEnabled(true) / start() habilitam com fade-in;
// setEnabled(false) / stop() disparam um fade-out curto (padrão 30 ms,
// 20–50 ms) determinístico por amostra. Ao atingir silêncio
// (<= kSilenceThreshold), o ganho é forçado a 0 e o gerador para de escrever
// completamente. panicMute() silencia no mesmo bloco (fechamento/erro).
// ============================================================================

class PinkNoiseGenerator
{
public:
    static constexpr float kSilenceThreshold = 1e-5f;

    PinkNoiseGenerator();

    // Próxima amostra de ruído rosa. Chamar na thread de áudio.
    // Aplica o fade linear corrente (se houver) e multiplica pelo nível.
    // Devolve exatamente 0.0f quando desligado e sem fade em andamento.
    float nextSample();

    void setLevel (float level)   { level_.store (level, std::memory_order_relaxed); }
    float level() const           { return level_.load (std::memory_order_relaxed); }

    // Habilita/desabilita com fade linear determinístico por amostra.
    // fadeSeconds <= 0 aplica a mudança de ganho imediatamente.
    void setEnabled (bool enabled, double fadeSeconds = 0.03, double sampleRate = 48000.0);
    bool isEnabled() const        { return enabled_.load (std::memory_order_acquire); }

    // Atalhos semânticos: start() = habilita com fade-in; stop() = desabilita
    // com fade-out curto (padrão 30 ms) e para a geração ao atingir silêncio.
    void start (double fadeSeconds = 0.03, double sampleRate = 48000.0);
    void stop  (double fadeSeconds = 0.03, double sampleRate = 48000.0);

    // Fade-in / fade-out lineares em segundos (message thread). A taxa é
    // calculada a partir da taxa de amostragem informada; 0 usa 48 kHz.
    // startFadeIn() também habilita o gerador; startFadeOut() o desabilita.
    void startFadeIn  (double seconds, double sampleRate = 48000.0);
    void startFadeOut (double seconds, double sampleRate = 48000.0);

    // True enquanto há fade em andamento.
    bool isFading() const { return fading_.load (std::memory_order_acquire); }

    // True enquanto o gerador pode produzir sinal (habilitado ou em fade-out).
    // Quando false, o Player pode pular completamente a escrita no buffer.
    bool isActive() const
    {
        return enabled_.load (std::memory_order_acquire)
               || fading_.load (std::memory_order_acquire);
    }

    // Ganho corrente do envelope (0..1). Vira 0.0f ao final do fade-out/panic.
    float currentGain() const { return gain_.load (std::memory_order_relaxed); }

    // Panic mute: silencia imediatamente (mesmo bloco) — queda de OSC / erro /
    // fechamento da janela. Zera ganho/nível, cancela fade e manda a audio
    // thread zerar os polos na próxima amostra.
    void panicMute();

    // Kill-switch incondicional (aliases semânticos de panicMute): não depende
    // de fade nem do estado do Timer; a injeção na callback para no próximo
    // bloco. panicStopPinkNoise() é o nome usado pela janela/ciclo de vida.
    void panicStop() { panicMute(); }
    void panicStopPinkNoise() { panicMute(); }

    // Reinicia o gerador (polos zerados, desligado, ganho 0, nível preservado).
    void reset();

private:
    juce::Random rng;
    std::atomic<float> level_ { 0.0f };

    // Envelope de fade (escrito na message thread, aplicado na audio thread).
    std::atomic<float> gain_   { 0.0f };   // ganho corrente do envelope (0..1)
    std::atomic<float> step_   { 0.0f };   // delta de ganho por amostra
    std::atomic<float> target_ { 0.0f };   // 0.0f (fade-out) ou 1.0f (fade-in)
    std::atomic<bool>  fading_ { false };
    std::atomic<bool>  enabled_ { false };
    std::atomic<bool>  resetFilters_ { false };

    float z1_ = 0.0f, z2_ = 0.0f, z3_ = 0.0f;   // só a audio thread toca
};

// Rotina de fechamento imediato usada por AutoEqWindow::closeButtonPressed():
// panic mute sem fade para garantir que o ruído não fique ativo ao fechar a
// janela. Devolve true se o gerador ficou inativo.
bool autoEqCloseButtonSilence (PinkNoiseGenerator& noise);
