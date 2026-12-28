#pragma once

#include "AutoEqModel.h"
#include "PinkNoise.h"

#include <array>
#include <functional>

// ============================================================================
// Ciclo de vida do AutoEQ (testável sem GUI): estado do ruído rosa, anexo ao
// Player, estágio da janela e snapshot/restore. AutoEqWindow delega para cá,
// de modo que os testes de integração headless exercitam exatamente o mesmo
// caminho de Parar ruído / closeButtonPressed().
// ============================================================================

enum class AutoEqLifecycleStage { Stage1 = 1, Stage2, Stage3, Stage4 };

class AutoEqLifecycle
{
public:
    static constexpr double kDefaultFadeIn  = 0.4;
    static constexpr double kDefaultFadeOut = 0.03;

    // Callbacks de integração (o MainComponent conecta no Player/OSC).
    std::function<void (PinkNoiseGenerator&)> onAttach;
    std::function<void ()> onDetach;
    std::function<void ()> onRestore;

    AutoEqLifecycle() = default;

    PinkNoiseGenerator& noise() noexcept             { return noise_; }
    const PinkNoiseGenerator& noise() const noexcept { return noise_; }

    // Abre/reabre a janela: estado limpo, Etapa 1, sem ruído e sem shutdown.
    void open()
    {
        if (attached_)
            detach();

        noise_.panicStopPinkNoise();
        noiseActive_ = false;
        shutdownDone_ = false;
        windowOpen_ = true;
        stage_ = AutoEqLifecycleStage::Stage1;
    }

    AutoEqLifecycleStage stage() const noexcept { return stage_; }
    void setStage (AutoEqLifecycleStage s) noexcept { stage_ = s; }
    void advanceTo (AutoEqLifecycleStage s) noexcept { stage_ = s; }

    // Anexa o gerador ao Player (idempotente).
    void attach()
    {
        if (attached_)
            return;

        attached_ = true;

        if (onAttach)
            onAttach (noise_);
    }

    void detach()
    {
        if (! attached_)
            return;

        attached_ = false;

        if (onDetach)
            onDetach();
    }

    // Liga o ruído rosa com fade-in e anexa ao Player.
    void startNoise (float level = 0.25f, double fadeIn = kDefaultFadeIn)
    {
        noise_.setLevel (level);
        noise_.start (fadeIn);
        noiseActive_ = true;
        attach();
    }

    // "Parar ruído": kill-switch imediato (sem esperar fade/Timer).
    void stopNoise (double fadeOut = kDefaultFadeOut)
    {
        (void) fadeOut;
        panicStopPinkNoise();
    }

    // Confirmação "OK" na tela de resultado da medição: para o ruído rosa
    // automaticamente na MESMA ação (kill-switch atômico), sem esperar fade.
    // Devolve true se o ruído ficou inativo.
    bool confirmMeasurementOk()
    {
        panicStopPinkNoise();
        return ! isNoiseActive();
    }

    // Kill-switch incondicional: zera ganho/nível no mesmo bloco, cancela fade
    // e desanexa do Player (a callback de áudio deixa de injetar).
    void panicStopPinkNoise()
    {
        noise_.panicStopPinkNoise();
        noiseActive_ = false;
        detach();
    }

    // Ruído ativo = estado lógico OU gerador ainda produzindo (fade/panic).
    bool isNoiseActive() const noexcept
    {
        return noiseActive_ || noise_.isActive();
    }

    bool isNoiseAttached() const noexcept { return attached_; }
    bool isWindowOpen() const noexcept    { return windowOpen_; }
    bool isClosedOrDestroyed() const noexcept { return ! windowOpen_; }
    bool isShutdownDone() const noexcept  { return shutdownDone_; }

    // Snapshot do mix/on capturado antes da preparação (MainComponent informa).
    void setMixSnapshot (const AutoEqMixSnapshot& snap) { mixSnapshot_ = snap; }
    const AutoEqMixSnapshot& mixSnapshot() const noexcept { return mixSnapshot_; }

    // Plano de restore: canais físicos reativados, EXCETO o canal RTA (permanece
    // mutado por padrão).
    std::array<bool, kNumChannels> restoredMixOn() const
    {
        return autoEqRestoreMixOnExcludingRta (mixSnapshot_);
    }

    // Fechamento seguro idempotente (closeButtonPressed / requestQuit /
    // closeInstance / destrutor): para o estado lógico, panicStop no ruído,
    // desanexa o Player e dispara o restore seguro UMA vez. Devolve true se
    // executou agora.
    bool close()
    {
        if (shutdownDone_)
            return false;

        shutdownDone_ = true;
        windowOpen_ = false;

        panicStopPinkNoise();

        if (onRestore)
            onRestore();

        return true;
    }

private:
    PinkNoiseGenerator noise_;
    bool noiseActive_ = false;
    bool attached_ = false;
    bool windowOpen_ = false;
    bool shutdownDone_ = false;
    AutoEqLifecycleStage stage_ = AutoEqLifecycleStage::Stage1;
    AutoEqMixSnapshot mixSnapshot_ {};
};
