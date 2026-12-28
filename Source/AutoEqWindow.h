#pragma once

#include "AutoEqModel.h"
#include "AutoEqEngine.h"
#include "AutoEqLifecycle.h"
#include "PinkNoise.h"
#include "MixerTheme.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <thread>
#include <vector>

// ============================================================================
// Janela AutoEQ: não-modal, redimensionável, singleton (uma instância por app).
// Fluxo: Etapa 1 (saída física, grupo, HPF/LPF, modo PEQ|GEQ|TEQ) → Etapa 2
// (ruído rosa, Auto-Gain, medidores, gráfico enviado x captado) → Etapa 3
// (medição sequencial por saída da fila, gráfico ao vivo) → Etapa 4 (Antes /
// Correção aplicada / Depois, gráfico sobreposto, 31 faders, A/B, Bypass,
// Zerar, Re-medir, Parar ruído, manter correção ao sair).
//
// O ciclo de vida do ruído/restore fica em AutoEqLifecycle (testável sem GUI).
// O shutdown é não-bloqueante: panicStop atômico no PinkNoise + detach do
// Player + restore seguro (canal RTA fora da reativação de mix/on) e
// destruição assíncrona via MessageManager::callAsync.
//
// OSC: NENHUM endereço de EQ de saída (Main LR / Bus 1–6) ou comutação
// PEQ|GEQ|TEQ existe no protocolo MR18Osc/XAirParams atuais — a janela usa
// fallback manual (diálogo de 3 botões) e nunca escreve em /fx/... implicitamente.
// ============================================================================

class AutoEqWindow : public juce::DocumentWindow,
                     private juce::Timer
{
public:
    static AutoEqWindow* getInstance();
    static AutoEqWindow* getExistingInstance() { return instance_; }
    static void closeInstance();
    static bool isInstanceOpen() { return instance_ != nullptr; }
    // Kill-switch estático seguro para requestQuit: não cria a janela.
    static void panicStopNoiseInstance();
    // Fechamento não-bloqueante garantido (requestQuit): para o Timer, faz
    // panicStop, restore seguro e agenda a destruição via callAsync.
    static void requestCloseInstance();

    // Callbacks de integração com o MainComponent/Player.
    std::function<void (PinkNoiseGenerator&)> onPinkNoiseAttached;
    std::function<void ()> onPinkNoiseDetached;
    std::function<void (const juce::String&)> onStatus;
    // Preparação (Etapa 1 → 2): snapshot + mute dos canais físicos + EQ/HPF do
    // RTA off. +48V NÃO é acionado aqui (controle manual pelo botão 48V).
    // Implementado pelo MainComponent (OSC real).
    std::function<void ()> onPrepare;
    // Restore seguro ao fechar/quitar: mix/on dos canais físicos de volta,
    // EXCLUINDO o canal RTA (permanece mutado). Implementado pelo MainComponent.
    std::function<void ()> onShutdownRestore;
    // Captura do canal RTA (Player::copyRtaSamples — lê só atomics; seguro na
    // message thread). Devolve o nº de amostras copiadas.
    std::function<int (float* dest, int n)> onFetchRtaSamples;
    // Referência do ruído rosa enviado (Player::copyPinkNoiseReferenceSamples,
    // ring buffer lock-free). Devolve o nº de amostras copiadas.
    std::function<int (float* dest, int n)> onFetchReferenceSamples;
    // +48V manual do canal RTA (único endereço auditado /headamp/NN/phantom,
    // canal físico 0..15). O AutoEQ nunca aciona +48V automaticamente.
    std::function<bool (int ch)> onGetPhantom;
    std::function<bool (int ch, bool on)> onSetPhantom;

    // Canal RTA (entrada de medição) escolhido na Etapa 1.
    int getRtaChannel() const { return model_.rtaChannel(); }

    // Estado observável (usado pela UI, MainComponent e testes).
    bool isNoiseActive() const { return lifecycle_.isNoiseActive(); }
    bool isClosedOrDestroyed() const { return lifecycle_.isClosedOrDestroyed(); }
    bool isShutdownDone() const { return lifecycle_.isShutdownDone(); }
    void setRestoreMixSnapshot (const AutoEqMixSnapshot& snap) { lifecycle_.setMixSnapshot (snap); }
    std::array<bool, kNumChannels> restoredMixOn() const { return lifecycle_.restoredMixOn(); }

    // Ações do usuário (também chamáveis por testes de integração).
    void startPinkNoise();
    void stopPinkNoise();            // Parar ruído / Desligar: kill-switch imediato
    void advanceToStage (int stageNumber);   // 1..4
    // Kill-switch atômico: zera ganho/nível, cancela fade e desanexa o Player.
    void panicStopPinkNoise();
    void requestShutdown();          // shutdown seguro: panicStop + restore
    void reopen();                   // reabre: Etapa 1 + visível

    // Botão X: shutdown não-bloqueante + destruição assíncrona garantida.
    void closeButtonPressed() override;

private:
    AutoEqWindow();
    ~AutoEqWindow() override;

    enum class Stage { Stage1, Stage2, Stage3, Stage4 };

    void showStage1();
    void showStage2();
    void showStage3();
    void showStage4();

    void onSelectOutput (int outputIndex);
    void onAutoGain();
    void onCancelAutoGain();
    void onMeasureNext();
    void applyMeasurement (const AutoEqEngine::Measurement& m, int outputIndex);
    void onShowManualFallback (const juce::String& outputName,
                               AutoEqEngine::Measurement m, int outputIndex);
    void onReset();
    void onReMeasure();

    void safeShutdown();   // idempotente: timer, Auto-Gain, panicStop, restore
    void cancelAutoGain();
    void stopPinkNoiseAndUpdateUi (const juce::String& statusText);
    void applyNoiseStoppedUi();

    // +48V manual (botão 48V da Etapa 1/2): envia só /headamp/NN/phantom no
    // canal físico com pré; sem suporte/confirmação exibe aviso manual.
    bool phantomStateForChannel (int ch) const;
    void handlePhantomToggle (bool on);
    void showPhantomStatus (const juce::String& text, bool warn);
    void refreshPhantomToggle();

    void timerCallback() override;
    void resized() override;
    void updateMeters();
    void updateLiveGraph();

    static AutoEqWindow* instance_;

    AutoEqModel model_;
    AutoEqLifecycle lifecycle_;   // declarado antes de engine_ (fornece o PinkNoise)
    AutoEqEngine engine_;

    Stage stage_ = Stage::Stage1;
    int currentOutputIndex_ = 0;
    bool autoGainRunning_ = false;
    std::thread autoGainThread_;       // thread do Auto-Gain (join no cancelar/fechar)
    bool keepCorrection_ = true;
    bool bypass_ = false;
    bool fallbackConfirmed_ = false;   // "Já mudei — Prosseguir" confirmado p/ a saída atual

    // Última medição (curvas da Etapa 4: Antes / Correção aplicada / Depois).
    bool hasMeasurement_ = false;
    std::array<float, 31> sentDb_ {};
    std::array<float, 31> capturedDb_ {};
    std::array<float, 31> beforeErrorDb_ {};
    std::array<float, 31> correctionDb_ {};
    std::array<float, 31> afterErrorDb_ {};

    juce::Component* content_ = nullptr;

    // Controles da Etapa 2 (atualizados pelo timer de medidores).
    juce::Label* rmsLabel_ = nullptr;
    juce::Label* clipLabel_ = nullptr;
    juce::Label* snrLabel_ = nullptr;
    juce::Label* xrunLabel_ = nullptr;
    juce::Label* levelLabel_ = nullptr;          // estado/nível do ruído rosa
    juce::TextButton* measureBtn_ = nullptr;
    juce::Slider* noiseLevelSlider_ = nullptr;   // ajuste manual liberado após o Auto-Gain

    // Gráfico comparativo (Etapa 2/3: enviado x captado; Etapa 4: 3 curvas).
    juce::Component* graph_ = nullptr;

    // +48V manual (Etapa 1/2).
    juce::ToggleButton* phantomToggle_ = nullptr;
    juce::Label* phantomStatusLabel_ = nullptr;
    std::array<bool, 16> phantomOn_ {};     // fallback local se onGetPhantom não estiver ligado
    juce::String phantomStatus_;

    // Buffers de captura (canal RTA) e referência (ruído rosa enviado), 4096.
    static constexpr int kCaptureSize = 4096;
    std::vector<float> rtaBuffer_ { std::vector<float> ((size_t) kCaptureSize, 0.0f) };
    std::vector<float> refBuffer_ { std::vector<float> ((size_t) kCaptureSize, 0.0f) };
    int liveGraphTick_ = 0;
};
