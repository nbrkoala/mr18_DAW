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
// Fluxo: Etapa 1 (saída física, Tipo/Full Range, HPF/LPF, modo PEQ|GEQ|TEQ,
// Input (microfone) e 48V manual) → Etapa 2 (ruído rosa, Auto-Gain só no
// ganho do Input, medidores, gráfico enviado x captado) → Etapa 3 (botão
// explícito que mede SOMENTE a saída selecionada na Etapa 1, com validação
// tardia de PEQ|GEQ|TEQ no clique; tela de resultado com OK / Refazer
// medição / Voltar; OK para o ruído rosa automaticamente) → Etapa 4 (Antes /
// Correção aplicada / Depois, gráfico sobreposto, 31 faders, seletor exclusivo
// A/B, Bypass, Zerar, Re-medir, Aplicar, Aplicar e fechar, Manter correção ao
// sair e badge persistente de status da mesa).
// Voltar funcional em todas as etapas/sub-estados/diálogos (exceto Etapa 1).
//
// O painel de conteúdo começa ABAIXO da barra de título (nunca cobre o botão
// X superior), então o X está sempre clicável em qualquer etapa. O VU meter
// do Input (microfone) mostra pico/hold e CLIP/saturação, alimentado por
// atomics do engine fora da audio callback, ao lado do ganho manual do Input.
// Etapa 3: a medição da saída selecionada é obrigatória (Avançar sem medir
// foca/abre o fluxo de medição) e toda transição à Etapa 4 executa
// panicStopPinkNoise() incondicional.
//
// O ciclo de vida do ruído/restore fica em AutoEqLifecycle (testável sem GUI).
// O shutdown é não-bloqueante: panicStop atômico no PinkNoise + detach do
// Player + restore seguro (canal RTA fora da reativação de mix/on) e
// destruição assíncrona via MessageManager::callAsync.
//
// DESTINO da correção (seletor na Etapa 1):
//  - "GEQ da saída" (PADRÃO/primário): escreve no GEQ NATIVO das saídas
//    (Main LR / Bus 1–6) via OSC real, confirmado por sonda em hardware
//    (MR18V2 fw 1.26): {out}/eq/{on,mode}, {out}/geq/{banda} (0..1 =
//    -15..+15 dB) e {out}/insert/on. Console X32/M32 é BLOQUEADO (protocolo
//    OSC diferente). Main LR tem um GEQ estéreo único → "Dual (L e R
//    separados)" fica desabilitado no destino nativo (com explicação).
//  - "Slot FX" (secundário, explícito): caminho via slot de FX
//    (/fx/N/type, /fx/N/par/NN, /lr|/bus/insert/{sel,on}) mantido de 169cc5d.
//
// Sequência nativa obrigatória (snapshot assíncrono 33 leituras c/ timeout 3 s
// sem escrever → aviso de insert → zerar flat + readback → ruído rosa; aplicar
// em lotes + reverificar com reenvio das divergentes até 2x; restore seguro em
// Cancelar/Voltar/Zerar/erro/fechar/Quit; persistência em AppSettings para
// recuperação pós-queda). Status sempre honesto (badge lista endereços exatos).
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
    // true quando o +48V exibido é confirmação de hardware (readback
    // /headamp/NN/phantom recebido da mesa); false = último valor
    // enviado/cacheado (sem confirmação do firmware).
    std::function<bool (int ch)> onGetPhantomConfirmed;
    // Solicita a LEITURA do +48V do canal (query OSC, nunca SET automático)
    // ao trocar o canal de medição na Etapa 1.
    std::function<void (int ch)> onRequestPhantomState;

    // -----------------------------------------------------------------------
    // Slot de FX — aplicação DIRETA na Midas MR18 (catálogo OSC X-Air
    // verificado: /fx/N/type, /fx/N/par/NN, /lr|/bus/insert/{sel,on}).
    //  - onSendFxStep: envia UM comando OSC; false = OSC inativo/rejeitado
    //    (a janela registra o endereço exato falho no badge — nunca finge
    //    sucesso).
    //  - onRequestFxState: pede readback (tipo + bandas + insert) para o
    //    snapshot de Restore e a confirmação após Aplicar.
    //  - onGetFxValue: lê o readback em cache (true = a mesa respondeu).
    //  - onSetChannelMute: muta/de-muta canal físico (USB L/R na medição
    //    Dual, para isolar L e R).
    // -----------------------------------------------------------------------
    std::function<bool (const juce::String& address, float value, bool asInt)> onSendFxStep;
    std::function<void (int fxSlot, int bandParCount, int targetBusIndex)> onRequestFxState;
    std::function<bool (const juce::String& address, float& value)> onGetFxValue;
    std::function<bool (int ch, bool muted)> onSetChannelMute;

    // Ganho do canal de medição (Input (microfone)): controle MANUAL separado
    // do nível do ruído rosa. Único endereço OSC auditado: /headamp/NN/gain
    // (pGain, Conv::Lin, -12..+60 dB), somente canais físicos 1..16.
    // O Auto-Gain atua exclusivamente neste ganho (nunca no ruído rosa).
    std::function<double (int ch)> onGetMeasurementGain;
    std::function<bool (int ch, double gainDb)> onSetMeasurementGain;

    // -----------------------------------------------------------------------
    // EQ NATIVO das saídas (Main LR / Bus 1–6) — destino PRIMÁRIO do AutoEQ.
    //  - onSendEqSet: envia UM comando OSC de EQ nativo; false = OSC inativo
    //    (a janela registra o endereço exato falho no badge — nunca finge
    //    sucesso).
    //  - onRequestOutputEqState: pede readback (eq/on + eq/mode + 31 bandas +
    //    insert/on) com fila de reenvio (tolerância a perda UDP).
    //  - onGetOutputEqValue: lê o readback em cache (true = a mesa respondeu).
    //  - onGetConsoleModel: modelo da mesa (do /xinfo) — bloqueia X32/M32.
    //  - onPersistNativeSnapshot / onClearNativeSnapshot: persistência do
    //    snapshot em AppSettings (recuperação pós-queda).
    // -----------------------------------------------------------------------
    std::function<bool (const juce::String& address, float value, bool asInt)> onSendEqSet;
    std::function<void (int busIndex)> onRequestOutputEqState;
    std::function<bool (const juce::String& address, float& value)> onGetOutputEqValue;
    std::function<juce::String ()> onGetConsoleModel;
    std::function<void (const juce::String& snapshot)> onPersistNativeSnapshot;
    std::function<void ()> onClearNativeSnapshot;

    // -----------------------------------------------------------------------
    // Bloqueio modal por etapa da janela principal (segurança + comparativo
    // A/B): true nas Etapas 1–3 (a interação com a janela principal do MR18
    // DAW fica bloqueada — overlay na message thread, SEM runModalLoop e sem
    // I/O/lock/aloc na thread de áudio); false na Etapa 4 (liberada para
    // play/pause e comparativo A/B) e IMEDIATAMENTE ao fechar (X / Aplicar e
    // fechar / Quit / erro), junto com o restore do snapshot.
    // -----------------------------------------------------------------------
    std::function<void (bool mainLocked)> onMainLockChanged;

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
    void stopPinkNoise();            // botão "Pink noise" (2º clique) / Desligar: kill-switch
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
    void showStage3Result();   // sub-estado: resultado da medição (OK/Refazer/Voltar)
    void showStage4();

    void onSelectOutput (int outputIndex);
    void onAutoGain();
    // Etapa 3: botão explícito mede SOMENTE a saída selecionada na Etapa 1.
    // A validação de divergência de EQ ocorre apenas neste clique.
    void onMeasureSelectedOutput();
    void performMeasurement (int outputIndex);
    void applyMeasurement (const AutoEqEngine::Measurement& m, int outputIndex);
    void onShowManualFallback (const juce::String& outputName, int outputIndex,
                               AutoEqMode chosenMode, AutoEqMode outputMode);
    void confirmMeasurementResult();   // OK: para o ruído rosa e vai à Etapa 4
    void onReset();
    void onReMeasure();

    // Etapa 3 → Etapa 4: exige medição válida da saída selecionada; sem ela,
    // foca/abre o fluxo de medição e não avança. Toda entrada na Etapa 4
    // executa panicStopPinkNoise() incondicional.
    void onAdvanceFromStage3();

    // Etapa 4: seletor exclusivo A/B (A = Original/Antes, B = Corrigido/Depois)
    // sincronizado com Bypass e com destaque visual imediato.
    void setAbSide (AutoEqABSide side);
    void refreshAbUi();

    // Aplicar (sem fechar) e Aplicar e fechar (respeita Manter correção ao
    // sair; se desmarcado restaura e fecha). Ambos executam panicStop antes.
    void applyCorrectionNow();
    void onApplyAndClose();
    void updateDeskStatusUi();

    // VU meter do Input: pico/hold/clip lidos dos atomics do engine na
    // message thread (Timer 30 Hz), nunca na audio callback.
    void updateVuMeter();

    // Bloqueio/liberação da janela principal por etapa (Etapas 1–3 bloqueadas;
    // Etapa 4 liberada; fechar restaura imediatamente). Message thread.
    void notifyMainLock();
    // Gate do "Pink noise": exige ao menos uma saída selecionada (Main LR ou
    // Bus ativo) — ver autoEqPinkNoiseGateOpen.
    bool pinkNoiseGateOpen() const;

    // Limpa o painel de conteúdo e zera TODOS os ponteiros de widgets.
    void destroyContent();
    // Área útil do painel: abaixo da barra de título (não cobre o X).
    juce::Rectangle<int> contentBounds();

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
    // Status sincero do +48V do canal atual (confirmado x cacheado) e resync
    // pelo timer quando a mesa responde à leitura (Etapa 1).
    void refreshPhantomChannelStatus();
    void refreshPhantomReadbackUi();

    // ---- GEQ NATIVO da saída (destino primário) ----
    // Estado da sequência obrigatória (snapshot → insert → flat → ruído) e da
    // aplicação (lotes + reverificação + reenvio das divergentes).
    enum class NativeFlow { Idle, Snapshot, InsertWarn, FlatZero, Ready };

    int nativeBusIndex() const;                       // busIndex da saída selecionada
    bool nativeDestinationAllowed() const;            // false em X32/M32
    void startNativeMeasureFlow();                    // dispara snapshot→insert→flat→ruído
    void advanceNativeFlow();                         // máquina de estados (timerCallback)
    void abortNativeFlow (const juce::String& msg);   // timeout/erro: sem escrever
    bool readNativeSnapshot();                        // lê 33 posições do cache
    void persistNativeSnapshot();                     // AppSettings (pós-queda)
    void sendNativeSteps (const std::vector<AutoEqNativeStep>& steps);   // em lotes (timer)
    void applyNativeToDesk();                         // Aplicar: plano + verificar + reenviar
    void restoreNativeToDesk();                       // restaura snapshot (seguro)
    void verifyNativeApply();                         // reverifica 33 posições (0,25 dB)
    bool nativeFlatConfirmed();                       // readback: GEQ flat (31×0.5, mode GEQ, on 1)
    void updateNativeBadge();                         // badge honesto (divergentes exatos)
    void maybeRestoreOnNavigate();                    // Voltar/troca de saída antes de aplicar

    // ---- Slot de FX (aplicação direta na MR18) ----
    int fxTargetBusIndex() const;                    // -1 = Main LR; 0..5 = Bus 1..6
    int fxBandParCount() const;                      // 32 (Stereo) / 64 (Dual)
    void refreshFxReadbackSnapshot();                // snapshot do slot a partir do cache
    std::vector<juce::String> sendFxSteps (const std::vector<AutoEqFxApplyStep>& steps,
                                           int& sentCount);
    void applyFxToDesk (bool restoring);             // sequência completa (tipo→bandas→insert)
    void verifyFxApplyReadback();                    // confirma tipo/insert via readback
    void muteUsbSides (bool muteLeft, bool muteRight);   // isolamento L/R (medição Dual)

    // Medição Dual: duas capturas (L com R mudo; R com L mudo).
    void onMeasureDual();
    void startDualMeasurement();
    void measureDualSide (bool rightSide);
    void startMeasurementForCurrentMode (int outputIndex);
    void updateStage4GraphCorrection();

    // Ganho manual do Input (microfone) e nível do ruído rosa (separados).
    // Visíveis/ajustáveis em TODAS as etapas.
    double measurementGainForChannel (int ch) const;
    bool applyMeasurementGainDb (double gainDb);
    void refreshMeasurementGainControl();
    void addMeasurementGainRow (juce::Component* panel, int y);
    void addNoiseLevelRow (juce::Component* panel, int y);
    void addBackButton (juce::Component* panel, int x, int y, int w, int h,
                        std::function<void()> onClick);

    void timerCallback() override;
    void resized() override;
    void updateMeters();
    void updateAutoGainProgress();
    void updateLiveGraph();

    // Fallback de clip (Etapa 2): aviso claro + atenuação GRADUAL do nível do
    // ruído rosa (×0,75 / ~250 ms, piso seguro 0,05) até o clip cessar; a
    // convergência ("medição pronta") só é declarada sem clip — no piso com
    // clip residual o estado é informado explicitamente. Message thread.
    void updateClipFallback();
    // Estado visual "em andamento" do botão Auto-Gain (SEMPRE visível: fundo
    // âmbar durante o ajuste; clique cancela).
    void setAutoGainButtonRunning (bool running);
    // Sincroniza o botão ÚNICO toggle "Pink noise" (estado + destaque verde
    // quando ativo) com o lifecycle.
    void refreshPinkNoiseToggle();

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
    bool stage3ShowingResult_ = false;  // sub-estado da Etapa 3 (resultado da medição)
    bool stage3BlockedHint_ = false;    // aviso de medição obrigatória visível
    int lastMeasuredOutputIndex_ = -1;

    // Etapa 4: A/B e status da mesa.
    AutoEqABSide abSide_ = AutoEqABSide::CorrectedB;
    AutoEqDeskStatus deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    AutoEqDeskStatus lastAppliedStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    juce::String fxBadgeDetail_;              // "N/M comandos FX enviados" ou endereços falhos

    // Slot de FX (aplicação direta): seleção na Etapa 1, correções por lado,
    // medição Dual, snapshot de Restore e verificação por readback.
    int fxSlot_ = 1;                                   // FX 1..FX 4
    AutoEqFxMode fxMode_ = AutoEqFxMode::Stereo;       // Stereo / Dual Graphic EQ
    std::array<float, 31> fxCorrL_ {};                 // correção 31 bandas (L / único)
    std::array<float, 31> fxCorrR_ {};                 // correção 31 bandas (R, modo Dual)
    std::array<float, 31> dualBeforeL_ {}, dualAfterL_ {};
    std::array<float, 31> dualBeforeR_ {}, dualAfterR_ {};
    bool dualMeasuredL_ = false;
    bool dualMeasuredR_ = false;
    bool dualGraphSideR_ = false;                      // lado exibido no gráfico (Dual)
    AutoEqFxSnapshot fxCachedSnapshot_;
    bool fxSnapshotTaken_ = false;
    bool fxVerifyPending_ = false;
    double fxVerifyDeadlineMs_ = 0.0;

    // ---- GEQ NATIVO da saída (destino primário) ----
    AutoEqDestination destination_ = AutoEqDestination::NativeGEQ;
    NativeFlow nativeFlow_ = NativeFlow::Idle;
    AutoEqNativeSnapshot nativeSnapshot_ {};        // estado lido da mesa (33 posições)
    bool nativeDeskModified_ = false;               // mesa alterada (flat/aplicar) → restaurar
    bool nativeApplied_ = false;                    // correção escrita (+ verificada)
    bool nativeInsertAsked_ = false;                // aviso de insert já mostrado nesta saída
    bool nativeMeasureAfterReady_ = false;          // medir automaticamente após flat confirmado
    int nativeBusAsked_ = -99;                      // busIndex do aviso de insert feito
    double nativeDeadlineMs_ = 0.0;                 // timeout da fase de medição (snapshot/flat)
    std::vector<AutoEqNativeStep> nativeSendQueue_ {};   // passos de APLICAR pendentes (lotes via timer)
    int nativeSendBatchIdx_ = 0;
    bool nativeApplyInFlight_ = false;              // aplicação enviando (fila drenando)
    bool nativeVerifyPending_ = false;              // aguardando readback p/ verificar aplicação
    double nativeVerifyDeadlineMs_ = 0.0;           // timeout da verificação de aplicação
    int nativeResendRoundsLeft_ = 2;                // reverificações/reenvios das divergentes
    std::vector<juce::String> nativeVerifyBad_ {};  // endereços divergentes/sem resposta
    int nativeVerifyConfirmed_ = 0;                 // posições confirmadas na última verificação
    juce::String nativeBadgeDetail_ {};             // detalhe honesto do badge (nativo)

    // VU meter do Input (microfone): pico/hold/clip lidos por timer.
    AutoEqVuMeterState vuState_;
    bool vuClipNotified_ = false;

    // Dimensões locais do painel de conteúdo (abaixo da barra de título).
    int contentW_ = 0;
    int contentH_ = 0;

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
    juce::Slider* noiseLevelSlider_ = nullptr;   // nível do ruído (sempre manual/livre)
    juce::Slider* inputGainSlider_ = nullptr;    // ganho do Input (microfone)
    juce::Label* inputGainLabel_ = nullptr;
    juce::Component* vuMeter_ = nullptr;         // VU meter de pico/hold/CLIP do Input
    juce::TextButton* pinkNoiseToggle_ = nullptr;    // botão ÚNICO "Pink noise" (Etapa 2)
    juce::TextButton* autoGainBtn_ = nullptr;        // "Auto-Gain" (toggle cancela em andamento)
    juce::Label* stage2InfoLabel_ = nullptr;         // informativo ↔ aviso de clip (âmbar)
    juce::Colour autoGainBtnIdleColour_ {};          // cores padrão do Auto-Gain (repouso)
    juce::Colour autoGainBtnIdleTextColour_ {};

    // Etapa 3: botão de medir (foco automático) e aviso de medição obrigatória.
    juce::TextButton* stage3MeasureBtn_ = nullptr;
    juce::Label* stage3HintLabel_ = nullptr;

    // Etapa 4: seletor A/B exclusivo, Bypass sincronizado e badge da mesa.
    juce::TextButton* abA_ = nullptr;
    juce::TextButton* abB_ = nullptr;
    juce::ToggleButton* bypassToggle_ = nullptr;
    juce::Label* deskStatusLabel_ = nullptr;

    // Fallback local (quando os callbacks do MainComponent não estão ligados).
    double measurementGainDb_ = 20.0;
    float manualNoiseLevel_ = 0.25f;
    double lastAutoGainAppliedDb_ = -999.0;

    // Fallback de clip → atenuação gradual do nível do ruído rosa (Etapa 2).
    bool clipFallbackActive_ = false;        // atenuando (clip ativo + ruído ligado)
    bool clipFallbackAtFloor_ = false;       // piso seguro atingido (clip residual)
    double clipFallbackNextMs_ = 0.0;        // próximo passo de atenuação (~250 ms)
    bool autoGainReduced_ = false;           // Auto-Gain reduziu o ganho do Input
    double autoGainStartDb_ = -999.0;        // ganho do Input antes do Auto-Gain

    // Gráfico comparativo (Etapa 2/3: enviado x captado; Etapa 4: 3 curvas).
    juce::Component* graph_ = nullptr;

    // +48V manual (Etapa 1/2): botão de ESTADO dedicado (TextButton toggle —
    // desligado esmaecido, ligado vermelho nítido); desabilitado sem pré ou
    // com o Input em Off.
    juce::TextButton* phantomToggle_ = nullptr;
    juce::Label* phantomStatusLabel_ = nullptr;
    std::array<bool, 16> phantomOn_ {};     // fallback local se onGetPhantom não estiver ligado
    juce::String phantomStatus_;
    bool phantomShownValid_ = false;        // resync do timer: estado já exibido?
    bool phantomShownOn_ = false;
    bool phantomShownConfirmed_ = false;

    // Buffers de captura (canal RTA) e referência (ruído rosa enviado), 4096.
    static constexpr int kCaptureSize = 4096;
    std::vector<float> rtaBuffer_ { std::vector<float> ((size_t) kCaptureSize, 0.0f) };
    std::vector<float> refBuffer_ { std::vector<float> ((size_t) kCaptureSize, 0.0f) };

    // Timer da UI/RTA em 30 fps (faixa pedida 30–60 fps), independente da
    // audio thread (ring buffers lock-free no Player).
    static constexpr int kUiTimerHz = 30;
};
