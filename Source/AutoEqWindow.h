#pragma once

#include "AutoEqModel.h"
#include "AutoEqEngine.h"
#include "PinkNoise.h"
#include "MixerTheme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <thread>
#include <vector>

// ============================================================================
// Janela AutoEQ: não-modal, redimensionável, singleton (uma instância por app).
// Fluxo: Etapa 1 (saída física, grupo, HPF/LPF, modo PEQ|GEQ|TEQ) → Etapa 2
// (ruído rosa, Auto-Gain, medidores RMS/dBFS/Clip/SNR/xrun) → Etapa 3
// (medição sequencial por saída da fila) → Etapa 4 (Antes / Correção aplicada /
// Depois, 31 faders, A/B, Bypass, Zerar, Re-medir, manter correção ao sair).
//
// O gerador de ruído rosa é injetado no Player (thread de áudio) via
// onPinkNoiseAttached/onPinkNoiseDetached; o shutdown seguro (fade-out +
// panic mute) roda no fechamento da janela e no quit do app.
//
// OSC: NENHUM endereço de EQ de saída (Main LR / Bus 1–6) ou comutação
// PEQ|GEQ|TEQ existe no protocolo MR18Osc/XAirParams atuais — a janela usa
// fallback manual (diálogo de 3 botões) e nunca escreve em /fx/... implicitamente.
// ============================================================================

class AutoEqWindow : public juce::DocumentWindow,
                     private juce::Timer
{
public:
    // Instância singleton (cria na primeira chamada). Não-modal.
    static AutoEqWindow* getInstance();
    static void closeInstance();
    static bool isInstanceOpen() { return instance_ != nullptr; }

    // Callbacks de integração com o MainComponent/Player.
    std::function<void (PinkNoiseGenerator&)> onPinkNoiseAttached;
    std::function<void ()> onPinkNoiseDetached;
    std::function<void (const juce::String&)> onStatus;
    // Preparação (Etapa 1 → 2): snapshot + mute dos canais físicos + EQ/HPF do
    // RTA off + +48V com aviso. Implementado pelo MainComponent (OSC real).
    std::function<void ()> onPrepare;
    // Restore seguro ao fechar/quitar: mix/on dos canais físicos de volta,
    // EXCLUINDO o canal RTA (permanece mutado). Implementado pelo MainComponent.
    std::function<void ()> onShutdownRestore;
    // Captura do canal RTA (Player::copyRtaSamples — lê só atomics, seguro na
    // message thread). Devolve o nº de amostras copiadas. MainComponent conecta.
    std::function<int (float* dest, int n)> onFetchRtaSamples;

    // Canal RTA (entrada de medição) escolhido na Etapa 1.
    int getRtaChannel() const { return model_.rtaChannel(); }

    void requestShutdown();   // shutdown seguro: fade-out do ruído + restore

    // Reabre a janela (após fechamento): volta à Etapa 1 e fica visível.
    void reopen();

private:
    AutoEqWindow();
    ~AutoEqWindow() override;

    void closeButtonPressed() override;

    enum class Stage { Stage1, Stage2, Stage3, Stage4 };

    void showStage1();
    void showStage2();
    void showStage3();
    void showStage4();

    void onSelectOutput (int outputIndex);
    void onStartPinkNoise();
    void onStopPinkNoise();
    void onAutoGain();
    void onCancelAutoGain();
    void onMeasureNext();
    void applyMeasurement (const AutoEqEngine::Measurement& m, int outputIndex);
    void onShowManualFallback (const juce::String& outputName,
                               AutoEqEngine::Measurement m, int outputIndex);
    void onReset();
    void onReMeasure();

    void safeShutdown();   // silencia ruído rosa (panic mute), desanexa e restaura snapshot

    // Cancela o Auto-Gain em andamento e junta a thread (o loop interno dorme
    // em fatias de 5 ms, então retorna quase imediatamente).
    void cancelAutoGain();
    // Desliga o ruído rosa de verdade (fade-out curto) e atualiza slider/label.
    void stopPinkNoiseAndUpdateUi (const juce::String& statusText);

    void timerCallback() override;
    void resized() override;
    void updateMeters();

    static AutoEqWindow* instance_;

    AutoEqModel model_;
    PinkNoiseGenerator pinkNoise_;
    AutoEqEngine engine_;

    Stage stage_ = Stage::Stage1;
    int currentOutputIndex_ = 0;
    bool pinkNoiseActive_ = false;
    bool noiseAttached_ = false;       // Player está apontando para pinkNoise_
    bool shutdownDone_ = false;        // shutdown/restore já executado (idempotente)
    bool autoGainRunning_ = false;
    std::thread autoGainThread_;       // thread do Auto-Gain (join no cancelar/fechar)
    bool keepCorrection_ = true;
    bool bypass_ = false;
    bool fallbackConfirmed_ = false;   // "Já mudei — Prosseguir" confirmado p/ a saída atual

    juce::Component* content_ = nullptr;

    // Controles da Etapa 2 (atualizados pelo timer de medidores).
    juce::Label* rmsLabel_ = nullptr;
    juce::Label* clipLabel_ = nullptr;
    juce::Label* snrLabel_ = nullptr;
    juce::Label* xrunLabel_ = nullptr;
    juce::Label* levelLabel_ = nullptr;          // estado/nível do ruído rosa
    juce::TextButton* measureBtn_ = nullptr;
    juce::Slider* noiseLevelSlider_ = nullptr;   // ajuste manual liberado após o Auto-Gain

    // Gráfico comparativo da Etapa 3 (ruído rosa alvo vs. captação, translúcido).
    juce::Component* graph_ = nullptr;

    // Buffer de captura do canal RTA alimentado pelo timer (message thread).
    std::vector<float> rtaBuffer_ { std::vector<float> (4096, 0.0f) };
};
