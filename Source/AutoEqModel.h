#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>   // ChangeBroadcaster
#include "XAirParams.h"                // kNumChannels
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

// Frequências centrais padrão das 1/3 de oitava (20 Hz .. 20 kHz).
extern const double kGeqFreqs[31];

// Limites de boost/corte da correção AutoEQ. O GEQ nativo/FX da mesa aceita a
// faixa física completa -15..+15 dB — NÃO há trava artificial em +3 dB. O
// limite de reforço nativo é +15 dB (teto físico OSC) e o corte é -15 dB. A
// correção é clampeada a [-15, +15] dB. (O seletor "Reforço máx." foi removido;
// maxBoostDb() fica no teto físico +15 dB por padrão.)
inline constexpr float kAutoEqBoostDefaultDb     = 15.0f;  // limite nativo (+15 dB)
inline constexpr float kAutoEqBoostPhysicalMaxDb = 15.0f;  // teto físico OSC (+15 dB)
inline constexpr float kAutoEqCutDb              = 15.0f;  // corte (fixo, -15 dB)

// ============================================================================
// Modelo puro do AutoEQ: saídas físicas, grupos, HPF/LPF, modo PEQ/GEQ/TEQ,
// 31 ganhos GEQ, canal RTA, ativo/inativo. Sem GUI, sem OSC, sem socket.
// Tudo determinístico e testável.
// ============================================================================

struct AutoEqOutput
{
    juce::String name;       // ex.: "Main LR", "Bus 1", "Bus 2"...
    bool physical = true;    // sempre true (apenas saídas físicas reais)
    int busIndex = -1;       // -1 = Main LR, 0..5 = Bus 1..6
    bool enabled = true;     // saída na fila de medição

    enum class Group { Sub, Grave, Medio, Agudo, FullRange };
    Group group = Group::FullRange;

    bool hpfOn = false;
    double hpfFreq = 20.0;       // HPF padrão = 20 Hz (Full Range: sem corte)
    bool lpfOn = false;
    double lpfFreq = 20000.0;    // LPF padrão = 20000 Hz (Full Range: sem corte)

    // 31 ganhos GEQ (bandas padrão de 1/3 de oitava, 25 Hz .. 20 kHz).
    std::array<double, 31> geqGains {};   // todos 0.0 por padrão
};

enum class AutoEqMode { PEQ, GEQ, TEQ };

// ============================================================================
// Store global do modo de EQ por saída física, sincronizado entre o painel de
// EQ do mixer (seletor PEQ | GEQ | TEQ) e a Etapa 1 do AutoEQ.
// Chave: busIndex (-1 = Main LR, 0..5 = Bus 1..6). Padrão: GEQ.
// ============================================================================
class AutoEqModeStore : public juce::ChangeBroadcaster
{
public:
    static constexpr int kNumOutputs = 7;   // Main LR + Bus 1..6

    AutoEqModeStore();   // padrão: GEQ em todas as saídas

    AutoEqMode modeFor (int busIndex) const;
    void setModeFor (int busIndex, AutoEqMode m);

private:
    std::array<AutoEqMode, kNumOutputs> modes_;
};

// Singleton do store (compartilhado entre inspector e AutoEqWindow).
AutoEqModeStore& autoEqModeStore();

// Rótulo do papel de um grupo (Sub/Grave/Médio/Agudo/Full Range).
juce::String autoEqGroupLabel (AutoEqOutput::Group g);

// ============================================================================
// Rótulos e navegação da janela (fonte única testável sem GUI).
// ============================================================================
inline juce::String autoEqTypeLabel()          { return juce::String::fromUTF8 ("Tipo:"); }
inline juce::String autoEqInputLabel()         { return juce::String::fromUTF8 ("Input (microfone)"); }
inline juce::String autoEqBackButtonLabel()    { return juce::String::fromUTF8 ("Voltar"); }
inline juce::String autoEqResultOkLabel()      { return juce::String::fromUTF8 ("OK"); }
inline juce::String autoEqResultReMeasureLabel() { return juce::String::fromUTF8 ("Refazer medição"); }

inline juce::StringArray autoEqResultActionLabels()
{
    return { autoEqResultOkLabel(), autoEqResultReMeasureLabel(), autoEqBackButtonLabel() };
}

// Etapa anterior do botão Voltar: 1 = início (sem Voltar), 2 -> 1, 3 -> 2, 4 -> 3.
inline int autoEqBackStageTarget (int stage)
{
    if (stage <= 1) return 0;
    if (stage >= 4) return 3;
    return stage - 1;
}

// Botão explícito da Etapa 3: mede SOMENTE a saída já selecionada na Etapa 1.
inline juce::String autoEqMeasureSelectedButtonLabel (const juce::String& outputName)
{
    return juce::String::fromUTF8 ("Medir saída selecionada: ") + outputName;
}

// Combo "Tipo:" da Etapa 1: itens Sub(0)..FullRange(4); Full Range é o padrão
// na abertura e no reset.
inline int autoEqTypeComboIndex (AutoEqOutput::Group g)
{
    return juce::jlimit (0, 4, (int) g);
}

inline AutoEqOutput::Group autoEqGroupForTypeComboIndex (int index)
{
    return (AutoEqOutput::Group) juce::jlimit (0, 4, index);
}

// Portão de validação de EQ: avaliado SOMENTE no clique do botão de medir a
// saída selecionada (nunca antes, nem em "Medir próxima saída").
//  - Ready: modo do EQ da saída alvo == modo escolhido na Etapa 1 → mede direto.
//  - ModeDiverged: divergente → diálogo manual para alterar novamente.
//  - InvalidOutput: índice fora da faixa.
enum class AutoEqMeasureGate { Ready, ModeDiverged, InvalidOutput };

inline AutoEqMeasureGate autoEqEvaluateMeasureGate (int outputIndex, int numOutputs,
                                                     AutoEqMode chosenMode,
                                                     AutoEqMode outputMode)
{
    if (outputIndex < 0 || outputIndex >= numOutputs)
        return AutoEqMeasureGate::InvalidOutput;

    if (outputMode != chosenMode)
        return AutoEqMeasureGate::ModeDiverged;

    return AutoEqMeasureGate::Ready;
}

// ============================================================================
// Menu da aplicação (macOS): itens extras registrados pelo app, na ordem.
// O JUCE entrega esses itens abaixo de "Configurações" e acima de "Services"
// (createStandardAppMenu: extras → separador → Services → Hide/Quit).
// IDs: 104 = Configurações (existente), 169 = AutoEQ (novo; não colide com
// os IDs 100..168 já usados nos menus Arquivo/Editar/Track/Plugin/Ajuda).
// ============================================================================
namespace AutoEqMenu
{
    constexpr int kIdSettings = 104;
    constexpr int kIdAutoEq   = 169;

    // Ordem dos itens extras (testável sem GUI).
    inline juce::StringArray itemOrder()
    {
        return { juce::String::fromUTF8 ("Configurações"),
                 juce::String::fromUTF8 ("AutoEQ") };
    }
}

// ============================================================================
// Fallback manual (diálogo de 3 botões). A MR18 não expõe comutação
// PEQ|GEQ|TEQ nem EQ de saída por OSC confirmado: o app pede a troca manual.
// Mapeia o índice do botão (AlertWindow: 1..3) para a ação.
// ============================================================================
enum class AutoEqFallbackAction { Cancel, Proceed, UseNativePeq };

inline AutoEqFallbackAction autoEqFallbackAction (int buttonIndex)
{
    switch (buttonIndex)
    {
        case 1:  return AutoEqFallbackAction::Proceed;        // "Já mudei — Prosseguir"
        case 2:  return AutoEqFallbackAction::UseNativePeq;   // "Usar PEQ nativo"
        default: return AutoEqFallbackAction::Cancel;         // "Cancelar" (3 ou inválido)
    }
}

// ============================================================================
// Snapshot de mix/on dos canais físicos para o restore seguro ao fechar.
// Regra: ao restaurar, o canal RTA NÃO é reativado (permanece mutado).
// ============================================================================
struct AutoEqMixSnapshot
{
    std::array<bool, kNumChannels> mixOn {};
    int rtaChannel = 16;
};

inline AutoEqMixSnapshot autoEqCaptureMixOn (const std::array<bool, kNumChannels>& mixOn, int rtaChannel)
{
    AutoEqMixSnapshot s;
    s.mixOn = mixOn;
    s.rtaChannel = rtaChannel;
    return s;
}

// Restaura mix/on de todos os canais físicos EXCETO o canal RTA.
inline std::array<bool, kNumChannels> autoEqRestoreMixOnExcludingRta (const AutoEqMixSnapshot& snap)
{
    auto out = snap.mixOn;

    if (snap.rtaChannel >= 0 && snap.rtaChannel < kNumChannels)
        out[(size_t) snap.rtaChannel] = false;   // RTA permanece mutado

    return out;
}

// ============================================================================
// +48V do canal RTA — SOMENTE manual (botão 48V). O AutoEQ nunca liga/desliga
// +48V sozinho na preparação, na medição nem no restore.
// Único endereço OSC auditado: paramAddress(ch, pPhantom) = "/headamp/NN/phantom"
// (XAirParams.h; Conv::Int 0/1), e apenas para canais físicos 1..16 (índice
// interno 0..15). O Aux estéreo (índice 16) não tem pré-amplificador.
// ============================================================================
inline bool autoEqRtaChannelHasPreamp (int rtaChannel)
{
    return rtaChannel >= 0 && rtaChannel < 16;
}

// O restore do AutoEQ nunca reenvia pPhantom por OSC.
inline bool autoEqRestoreSendsParam (int paramId)
{
    return paramId >= 0 && paramId < kNumParams && paramId != (int) pPhantom;
}

// ============================================================================
// Ganho do canal de medição (Input (microfone)) — controle MANUAL separado do
// nível do ruído rosa. Endereço OSC auditado: paramAddress(ch, pGain) =
// "/headamp/NN/gain" (Conv::Lin, -12..+60 dB), apenas canais físicos 1..16.
// O Auto-Gain atua exclusivamente neste ganho (nunca no nível do ruído rosa).
// ============================================================================
inline bool autoEqMeasurementGainAvailable (int rtaChannel)
{
    return autoEqRtaChannelHasPreamp (rtaChannel);
}

inline double autoEqMeasurementGainMinDb() { return paramDef (pGain).lo; }
inline double autoEqMeasurementGainMaxDb() { return paramDef (pGain).hi; }

inline double autoEqClampMeasurementGainDb (double gainDb)
{
    return juce::jlimit (paramDef (pGain).lo, paramDef (pGain).hi, gainDb);
}

// Nível do ruído rosa é independente do Auto-Gain (0..1).
inline float autoEqClampNoiseLevel (double level)
{
    return (float) juce::jlimit (0.0, 1.0, level);
}

// ============================================================================
// Fallback de CLIP → atenuação GRADUAL do NÍVEL DO RUÍDO ROSA (Etapa 2).
// Se o CLIP persistir/reaparecer no Input (microfone) — ou o Auto-Gain já
// tiver reduzido o ganho — a Etapa 2 exibe aviso claro e ATENUA gradualmente o
// nível do ruído rosa (×0,75 a cada ~250 ms) até o piso SEGURO (0,05: ainda
// audível o suficiente para a medição; abaixo disso a referência vira ruído
// inútil). A convergência ("medição pronta") só é declarada quando o clip
// cessa; no piso com clip residual o estado é informado explicitamente.
// PinkNoiseGenerator::setLevel é atômico (lido pela callback de áudio): zero
// I/O, rede, lock ou alocação na thread de áudio.
// ============================================================================
inline constexpr float  kAutoEqClipFallbackFloor      = 0.05f;   // piso seguro
inline constexpr float  kAutoEqClipFallbackFactor     = 0.75f;   // passo por tick
inline constexpr double kAutoEqClipFallbackIntervalMs = 250.0;   // debounce

// Próximo nível da atenuação gradual: multiplica pelo fator e respeita o piso
// seguro (nunca abaixo do piso). Pura e testável.
inline float autoEqClipFallbackNextLevel (float level,
                                          float floorLevel = kAutoEqClipFallbackFloor)
{
    const float lo = juce::jlimit (0.0f, 1.0f, floorLevel);
    return juce::jmax (lo, level * kAutoEqClipFallbackFactor);
}

// ============================================================================
// Área útil de conteúdo da AutoEqWindow: sempre ABAIXO da barra de título
// (nunca cobre o botão X de fechar) e dentro da borda redimensionável.
// ============================================================================
struct AutoEqWindowRect
{
    int x = 0, y = 0, w = 0, h = 0;
};

inline AutoEqWindowRect autoEqContentAreaForWindow (int windowW, int windowH,
                                                    int borderLeft, int borderTop,
                                                    int borderRight, int borderBottom)
{
    const int x = juce::jmax (0, borderLeft);
    const int y = juce::jmax (0, borderTop);
    const int w = juce::jmax (0, windowW - x - juce::jmax (0, borderRight));
    const int h = juce::jmax (0, windowH - y - juce::jmax (0, borderBottom));
    return { x, y, w, h };
}

// O conteúdo começa em/below do fim da barra de título (y da área do título
// + altura do título), portanto não intercepta cliques no botão X.
inline bool autoEqContentClearsTitleBar (const AutoEqWindowRect& area, int titleBarBottom)
{
    return area.y >= titleBarBottom && area.w > 0 && area.h > 0;
}

// ============================================================================
// VU meter do Input (microfone): pico + hold + CLIP/saturação. A UI lê os
// valores atômicos do engine (alimentados pelo ring buffer lock-free fora da
// audio callback thread) e atualiza este estado na message thread (Timer).
// ============================================================================
inline constexpr float kAutoEqVuFloorDb = -120.0f;
inline constexpr float kAutoEqVuClipPeakLinear = 0.99f;   // ~ -0.1 dBFS

inline float autoEqLinearToDbfs (float linear, float floorDb = kAutoEqVuFloorDb)
{
    return linear > 1.0e-7f ? 20.0f * std::log10 (linear) : floorDb;
}

inline float autoEqBlockPeakLinear (const float* samples, int n)
{
    float peak = 0.0f;

    if (samples == nullptr || n <= 0)
        return peak;

    for (int i = 0; i < n; ++i)
        peak = juce::jmax (peak, std::abs (samples[i]));

    return peak;
}

inline float autoEqBlockPeakDb (const float* samples, int n)
{
    return autoEqLinearToDbfs (autoEqBlockPeakLinear (samples, n));
}

inline bool autoEqIsClipPeak (float peakLinear)
{
    return peakLinear >= kAutoEqVuClipPeakLinear;
}

// Ballística do VU (suavização de ataque/queda) — pura e testável:
//  - subida rápida (ataque ~12 ms) para o pico aparecer na hora;
//  - descida lenta (release ~220 ms) para a barra deslizar suavemente;
//  - dt <= 0 devolve o alvo (primeiro quadro/reabertura não "gruda" no zero).
inline float autoEqVuBallisticStep (float displayDb, float targetDb, double dtMs,
                                    float attackMs = 12.0f, float releaseMs = 220.0f)
{
    if (dtMs <= 0.0)
        return juce::jlimit (kAutoEqVuFloorDb, 0.0f, targetDb);

    const float tau = juce::jmax (0.1f, targetDb >= displayDb ? attackMs : releaseMs);
    const float alpha = 1.0f - std::exp ((float) (-dtMs / (double) tau));
    const float next = displayDb + (targetDb - displayDb) * alpha;

    return juce::jlimit (kAutoEqVuFloorDb, 0.0f, next);
}

// Status sincero do +48V ao trocar de canal: distingue readback confirmado
// pela mesa (push xremote /headamp/NN/phantom) de último valor enviado/cacheado
// sem confirmação de hardware.
inline juce::String autoEqPhantomSyncStatus (int channelOneBased, bool on, bool confirmed)
{
    juce::String text = "+48V do canal " + juce::String (channelOneBased).paddedLeft ('0', 2) + ": "
        + (on ? juce::String::fromUTF8 ("ligado") : juce::String::fromUTF8 ("desligado"));

    if (confirmed)
        text += juce::String::fromUTF8 (" — confirmado pela mesa (readback xremote).");
    else
        text += juce::String::fromUTF8 (" — último valor enviado/cacheado; sem confirmação do firmware.");

    return text;
}

// Aviso claro de sobrecarga: o clip afeta/invalida a medição. Na Etapa 2 o
// fallback atenua gradualmente o nível do ruído rosa até o clip cessar.
inline juce::String autoEqVuClipWarning()
{
    return juce::String::fromUTF8 (
        "CLIP / saturação no Input (microfone): a sobrecarga afeta e pode invalidar a "
        "medição — na Etapa 2 o nível do ruído rosa é atenuado gradualmente até o "
        "clip cessar; fora dela, reduza o ganho do Input ou afaste o microfone.");
}

// Texto informativo padrão da Etapa 2 (o label vira aviso âmbar de clip quando
// o fallback de atenuação está ativo — AutoEqWindow::updateClipFallback).
inline juce::String autoEqStage2InfoText()
{
    return juce::String::fromUTF8 (
        "O Auto-Gain age exclusivamente no ganho do Input (microfone) — sobe E desce "
        "até a captação convergir; em clip, o nível do ruído rosa é atenuado "
        "gradualmente até o clip cessar. Nível do ruído e ganho do Input têm "
        "controles manuais separados, livres em todas as etapas.");
}

// Tooltip do botão "Pink noise" (toggle estilo Auto-Gain): exige saída
// selecionada (Main LR ou Bus ativo); 1º clique liga, 2º clique para.
inline juce::String autoEqPinkNoiseTooltip()
{
    return juce::String::fromUTF8 (
        "Ruído rosa (injeção local no Player): 1º clique LIGA no primeiro "
        "clique (fade-in 0,4 s); 2º clique PARA (kill-switch imediato). Exige "
        "uma saída selecionada (Main LR ou Bus ativo). A preparação do GEQ "
        "nativo (snapshot → insert → flat → readback) acontece ao iniciar a "
        "medição (Etapa 3) e gateia só a captura — nunca o ruído.");
}

// Tooltips do botão Auto-Gain (Etapa 2): repouso e "em andamento" — o botão
// PERMANECE visível durante todo o ajuste (fundo âmbar; clique cancela).
inline juce::String autoEqAutoGainTooltip()
{
    return juce::String::fromUTF8 (
        "Ajusta SOMENTE o ganho do canal de medição (Input (microfone)) — sobe E "
        "desce — convergindo ao alvo de captação. Em clip, o nível do ruído rosa é "
        "atenuado gradualmente até o clip cessar. Clique durante o ajuste para "
        "CANCELAR (Voltar/X também cancelam com restore seguro).");
}

inline juce::String autoEqAutoGainRunningTooltip()
{
    return juce::String::fromUTF8 (
        "Auto-Gain EM ANDAMENTO (botão visível em âmbar) — clique para CANCELAR. "
        "Voltar/X também cancelam com restore seguro.");
}

struct AutoEqVuMeterState
{
    float peakDb = kAutoEqVuFloorDb;       // pico do último bloco analisado
    float heldPeakDb = kAutoEqVuFloorDb;   // pico máximo retido (hold)
    bool clip = false;                     // saturação detectada (latched)
    double holdUntilMs = 0.0;
    double lastUpdateMs = 0.0;

    void reset()
    {
        peakDb = kAutoEqVuFloorDb;
        heldPeakDb = kAutoEqVuFloorDb;
        clip = false;
        holdUntilMs = 0.0;
        lastUpdateMs = 0.0;
    }

    // Atualiza pico/hold/CLIP; devolve true se este bloco entrou em saturação.
    bool update (float blockPeakDb, bool blockClip, double nowMs,
                 double holdMs = 1500.0, double decayDbPerSec = 12.0)
    {
        peakDb = juce::jlimit (kAutoEqVuFloorDb, 0.0f, blockPeakDb);

        const bool clipNow = blockClip || peakDb >= -0.1f;

        if (clipNow)
        {
            clip = true;
            heldPeakDb = 0.0f;
            holdUntilMs = nowMs + holdMs;
        }
        else if (peakDb >= heldPeakDb)
        {
            heldPeakDb = peakDb;
            holdUntilMs = nowMs + holdMs;
        }
        else if (nowMs > holdUntilMs)
        {
            const double from = juce::jmax (lastUpdateMs, holdUntilMs);
            const double dt = juce::jmax (0.0, (nowMs - from) / 1000.0);
            heldPeakDb = juce::jmax (peakDb, heldPeakDb - (float) (dt * decayDbPerSec));
        }

        lastUpdateMs = nowMs;
        return clipNow;
    }
};

// ============================================================================
// Etapa 3: a medição da saída selecionada é OBRIGATÓRIA antes de avançar para
// a Etapa 4; sem medição válida concluída o avanço é bloqueado e o fluxo foca
// o botão de medir a saída selecionada.
// ============================================================================
inline bool autoEqHasValidMeasurementForSelected (bool hasMeasurement,
                                                  int measuredOutputIndex,
                                                  int selectedOutputIndex)
{
    return hasMeasurement && measuredOutputIndex >= 0
        && measuredOutputIndex == selectedOutputIndex;
}

enum class AutoEqStage3Advance { Allowed, BlockedNoMeasurement };

inline AutoEqStage3Advance autoEqEvaluateStage3Advance (bool hasMeasurement,
                                                        int measuredOutputIndex,
                                                        int selectedOutputIndex)
{
    return autoEqHasValidMeasurementForSelected (hasMeasurement, measuredOutputIndex, selectedOutputIndex)
               ? AutoEqStage3Advance::Allowed
               : AutoEqStage3Advance::BlockedNoMeasurement;
}

inline juce::String autoEqStage3BlockedMessage()
{
    return juce::String::fromUTF8 (
        "Medição obrigatória: clique em \"Medir saída selecionada\" e conclua a medição "
        "antes de avançar para a Etapa 4.");
}

// ============================================================================
// Etapa 4: seletor A/B exclusivo (nunca ambos ativos) e rótulos explícitos.
//  - A (Original / Antes): sempre o estado anterior à correção;
//  - B (Corrigido / Depois): sempre a correção aplicada.
// ============================================================================
enum class AutoEqABSide { OriginalA, CorrectedB };

inline juce::String autoEqABSideLabel (AutoEqABSide side)
{
    return side == AutoEqABSide::OriginalA
               ? juce::String::fromUTF8 ("A (Original / Antes)")
               : juce::String::fromUTF8 ("B (Corrigido / Depois)");
}

inline AutoEqABSide autoEqABSideForClick (AutoEqABSide /*current*/, bool clickOnBSegment)
{
    return clickOnBSegment ? AutoEqABSide::CorrectedB : AutoEqABSide::OriginalA;
}

// ============================================================================
// Etapa 4: botões Aplicar / Aplicar e fechar + indicador persistente do estado
// da mesa ("Mesa: ...").
// ============================================================================
inline juce::String autoEqApplyLabel()          { return juce::String::fromUTF8 ("Aplicar"); }
inline juce::String autoEqApplyAndCloseLabel()  { return juce::String::fromUTF8 ("Aplicar e fechar"); }

// Status da mesa no badge persistente da Etapa 4. O GEQ NATIVO das saídas
// (Main LR / Bus 1–6) é o destino primário e existe via OSC (confirmado por
// sonda em hardware MR18V2 fw 1.26) — ver a seção "GEQ NATIVO" abaixo. O
// caminho Slot FX é secundário. "NotAppliedLocal" = nada escrito na mesa
// (apenas local / snapshot abortado); "SentUnconfirmed" = enviado mas sem
// confirmação completa das 33 posições (o badge lista os endereços exatos).
enum class AutoEqDeskStatus { NotAppliedLocal, SentUnconfirmed, Applied, RestoredPending };

inline juce::String autoEqDeskStatusLabel (AutoEqDeskStatus s)
{
    switch (s)
    {
        case AutoEqDeskStatus::SentUnconfirmed:
            return juce::String::fromUTF8 ("Mesa: enviado sem confirmação (verifique no app/mesa)");
        case AutoEqDeskStatus::Applied:
            return juce::String::fromUTF8 ("Mesa: aplicado");
        case AutoEqDeskStatus::RestoredPending:
            return juce::String::fromUTF8 ("Mesa: restaurado / pendente");
        case AutoEqDeskStatus::NotAppliedLocal:
        default:
            return juce::String::fromUTF8 ("Mesa: não aplicado (apenas local)");
    }
}

// ============================================================================
// Aplicação DIRETA na Midas MR18 via Slot de FX (auditoria do catálogo OSC
// X-Air/MR18 — endereços verificados em hardware XR18 fw 1.26, mesma família
// X-Air/MR18):
//   - /fx/N/type          (int 0..60): 27 = Dual Graphic EQ, 28 = Stereo Graphic EQ
//   - /fx/N/par/NN        (float 0..1): bandas GEQ, escala lin -15..+15 dB
//                                       (0.5 = 0 dB "flat"); Stereo: par 01..31
//                                       (31 bandas) + par 32 (master);
//                         Dual: par 01..31 = L, par 32 = master L,
//                               par 33..63 = R, par 64 = master R
//   - /lr/insert/sel      (int): slot de FX estéreo do Main LR (1..4 = Fx1..Fx4)
//   - /lr/insert/on       (int 0/1): insert do Main LR
//   - /bus/N/insert/sel   (int): Fx{n}A = 1+(n-1)*2 ... Fx{n}B (bus mono usa a
//                                metade A do slot estéreo)
//   - /bus/N/insert/on    (int 0/1)
// NOTA: o caminho PRIMÁRIO é o GEQ NATIVO das saídas (seção "GEQ NATIVO"
// abaixo — {out}/eq/{on,mode}, {out}/geq/{banda}), confirmado por sonda em
// hardware. O Slot FX aqui é a opção SECUNDÁRIA explícita. Se o firmware
// rejeitar algum pacote (OSC inativo/endereço inexistente), o endereço exato
// falho é registrado no badge de status (nunca fingir sucesso).
// ============================================================================
enum class AutoEqFxMode { Stereo, Dual };   // Stereo Graphic EQ / Dual Graphic EQ

inline juce::String autoEqFxModeLabel (AutoEqFxMode m)
{
    return m == AutoEqFxMode::Stereo
               ? juce::String::fromUTF8 ("Stereo (L+R)")
               : juce::String::fromUTF8 ("Dual (L e R separados)");
}

// Tipos de engine verificados no catálogo (/fx/N/type).
inline constexpr int kAutoEqFxTypeStereoGEQ = 28;   // "Stereo Graphic EQ"
inline constexpr int kAutoEqFxTypeDualGEQ   = 27;   // "Dual Graphic EQ"

inline int autoEqFxTypeForMode (AutoEqFxMode m)
{
    return m == AutoEqFxMode::Stereo ? kAutoEqFxTypeStereoGEQ : kAutoEqFxTypeDualGEQ;
}

inline constexpr int kAutoEqFxSlots = 4;            // FX 1..FX 4

// Endereços OSC reais (família X-Air/MR18).
inline juce::String autoEqFxTypeAddress (int slotOneBased)
{
    return "/fx/" + juce::String (juce::jlimit (1, kAutoEqFxSlots, slotOneBased)) + "/type";
}

inline juce::String autoEqFxParAddress (int slotOneBased, int parOneBased)
{
    return "/fx/" + juce::String (juce::jlimit (1, kAutoEqFxSlots, slotOneBased))
           + "/par/" + juce::String (juce::jlimit (1, 64, parOneBased)).paddedLeft ('0', 2);
}

inline juce::String autoEqLrInsertSelAddress() { return "/lr/insert/sel"; }
inline juce::String autoEqLrInsertOnAddress()  { return "/lr/insert/on"; }

inline juce::String autoEqBusInsertSelAddress (int busOneBased)
{
    return "/bus/" + juce::String (juce::jlimit (1, 6, busOneBased)) + "/insert/sel";
}

inline juce::String autoEqBusInsertOnAddress (int busOneBased)
{
    return "/bus/" + juce::String (juce::jlimit (1, 6, busOneBased)) + "/insert/on";
}

// Valores do seletor de insert.
//  Main LR (estéreo): enum fxstereo — OFF=0, Fx1..Fx4 = 1..4 (slot do engine).
//  Bus (mono):        enum fxslot  — OFF=0, Fx1A=1, Fx1B=2, Fx2A=3 ... Fx4B=8;
//                     um bus mono recebe a metade A do slot estéreo.
inline int autoEqLrInsertSelValue (int fxSlotOneBased)
{
    return juce::jlimit (1, kAutoEqFxSlots, fxSlotOneBased);
}

inline int autoEqBusInsertSelValue (int fxSlotOneBased)
{
    return 1 + (juce::jlimit (1, kAutoEqFxSlots, fxSlotOneBased) - 1) * 2;   // Fx{n}A
}

// Escala das bandas GEQ: float OSC 0..1 ↔ dB (lin -15..+15; 0.5 = flat).
inline float autoEqGeqDbToOsc01 (float gainDb)
{
    return (juce::jlimit (-15.0f, 15.0f, gainDb) + 15.0f) / 30.0f;
}

inline float autoEqGeqOsc01ToDb (float osc01)
{
    return juce::jlimit (-15.0f, 15.0f, osc01) * 30.0f - 15.0f;
}

// Índice do par (/fx/N/par/NN, 1-based) de uma banda:
//  Stereo: banda 0..30 → par 1..31 (master = par 32, sempre flat).
//  Dual:   L banda 0..30 → par 1..31 (master L = 32);
//          R banda 0..30 → par 33..63 (master R = 64).
inline int autoEqFxBandParIndex (AutoEqFxMode mode, int band, bool rightSide)
{
    const int b = juce::jlimit (0, 30, band) + 1;

    if (mode == AutoEqFxMode::Stereo)
        return b;

    return rightSide ? (32 + b) : b;
}

inline int autoEqFxMasterParIndex (AutoEqFxMode mode, bool rightSide)
{
    if (mode == AutoEqFxMode::Stereo)
        return 32;

    return rightSide ? 64 : 32;
}

// Um passo OSC da sequência de aplicação (endereço real + valor).
struct AutoEqFxApplyStep
{
    juce::String address;
    float value = 0.0f;
    bool asInt = false;
};

// Sequência completa de aplicação direta no slot FX (tipo → bandas → masters →
// insert sel → insert on). Clamps de correção do AutoEQ (faixa nativa completa
// -15..+15 dB; `maxBoostDb` padrão +15) aplicados antes da escala OSC;
// masters sempre flat (0 dB).
inline std::vector<AutoEqFxApplyStep> autoEqBuildFxApplySteps (int fxSlotOneBased,
                                                               AutoEqFxMode mode,
                                                               const std::array<float, 31>& gainsL,
                                                               const std::array<float, 31>& gainsR,
                                                               int targetBusIndex,   // -1 = Main LR
                                                               float maxBoostDb = kAutoEqBoostDefaultDb)
{
    std::vector<AutoEqFxApplyStep> steps;
    const int slot = juce::jlimit (1, kAutoEqFxSlots, fxSlotOneBased);

    // 1) Tipo do engine do slot.
    steps.push_back ({ autoEqFxTypeAddress (slot), (float) autoEqFxTypeForMode (mode), true });

    // 2) Bandas (corte -15 dB fixo; reforço até `maxBoostDb`, clamp -15..+15).
    const auto clampGain = [maxBoostDb] (float db)
    {
        return juce::jlimit (-kAutoEqCutDb, juce::jlimit (0.0f, kAutoEqBoostPhysicalMaxDb, maxBoostDb), db);
    };

    for (int b = 0; b < 31; ++b)
        steps.push_back ({ autoEqFxParAddress (slot, autoEqFxBandParIndex (mode, b, false)),
                           autoEqGeqDbToOsc01 (clampGain (gainsL[(size_t) b])), false });

    if (mode == AutoEqFxMode::Dual)
        for (int b = 0; b < 31; ++b)
            steps.push_back ({ autoEqFxParAddress (slot, autoEqFxBandParIndex (mode, b, true)),
                               autoEqGeqDbToOsc01 (clampGain (gainsR[(size_t) b])), false });

    // 3) Masters flat.
    steps.push_back ({ autoEqFxParAddress (slot, autoEqFxMasterParIndex (mode, false)),
                       autoEqGeqDbToOsc01 (0.0f), false });

    if (mode == AutoEqFxMode::Dual)
        steps.push_back ({ autoEqFxParAddress (slot, autoEqFxMasterParIndex (mode, true)),
                           autoEqGeqDbToOsc01 (0.0f), false });

    // 4) Insert + ativação na saída selecionada.
    if (targetBusIndex < 0)
    {
        steps.push_back ({ autoEqLrInsertSelAddress(),
                           (float) autoEqLrInsertSelValue (slot), true });
        steps.push_back ({ autoEqLrInsertOnAddress(), 1.0f, true });
    }
    else
    {
        const int bus = targetBusIndex + 1;   // busIndex 0..5 → Bus 1..6
        steps.push_back ({ autoEqBusInsertSelAddress (bus),
                           (float) autoEqBusInsertSelValue (slot), true });
        steps.push_back ({ autoEqBusInsertOnAddress (bus), 1.0f, true });
    }

    return steps;
}

// Snapshot do slot FX para Restore (quando "Manter correção ao sair" estiver
// desmarcado ou ao Zerar). hasType/hasInsert indicam se o readback da mesa
// trouxe o estado anterior; sem readback, o restore cai em GEQ flat + insert
// desligado (honesto, nunca inventa estado).
struct AutoEqFxSnapshot
{
    bool hasSnapshot = false;
    int slot = 1;
    AutoEqFxMode mode = AutoEqFxMode::Stereo;
    bool hasType = false;
    int typeValue = -1;
    bool hasInsert = false;
    int insertSel = 0;
    bool insertOn = false;
    std::array<float, 31> gainsL {};
    std::array<float, 31> gainsR {};
};

// Plano de restore: usa o snapshot se houver; caso contrário, GEQ flat
// (0 dB) + insert desligado no slot/alvo.
inline std::vector<AutoEqFxApplyStep> autoEqBuildFxRestoreSteps (const AutoEqFxSnapshot& snap,
                                                                 int fxSlotOneBased,
                                                                 int targetBusIndex)
{
    std::array<float, 31> flat {};
    flat.fill (0.0f);

    const int slot = juce::jlimit (1, kAutoEqFxSlots, fxSlotOneBased);
    const auto mode = snap.hasSnapshot ? snap.mode : AutoEqFxMode::Stereo;

    std::vector<AutoEqFxApplyStep> steps;

    if (snap.hasSnapshot && snap.hasType)
        steps.push_back ({ autoEqFxTypeAddress (slot), (float) snap.typeValue, true });
    else
        steps.push_back ({ autoEqFxTypeAddress (slot), (float) autoEqFxTypeForMode (mode), true });

    const auto& gl = snap.hasSnapshot ? snap.gainsL : flat;
    const auto& gr = snap.hasSnapshot ? snap.gainsR : flat;

    for (int b = 0; b < 31; ++b)
        steps.push_back ({ autoEqFxParAddress (slot, autoEqFxBandParIndex (mode, b, false)),
                           autoEqGeqDbToOsc01 (gl[(size_t) b]), false });

    if (mode == AutoEqFxMode::Dual)
        for (int b = 0; b < 31; ++b)
            steps.push_back ({ autoEqFxParAddress (slot, autoEqFxBandParIndex (mode, b, true)),
                               autoEqGeqDbToOsc01 (gr[(size_t) b]), false });

    steps.push_back ({ autoEqFxParAddress (slot, autoEqFxMasterParIndex (mode, false)),
                       autoEqGeqDbToOsc01 (0.0f), false });

    if (mode == AutoEqFxMode::Dual)
        steps.push_back ({ autoEqFxParAddress (slot, autoEqFxMasterParIndex (mode, true)),
                           autoEqGeqDbToOsc01 (0.0f), false });

    // Insert: restaura o estado lido; sem readback, desliga (safe).
    const bool insertOn = (snap.hasSnapshot && snap.hasInsert) ? snap.insertOn : false;

    if (targetBusIndex < 0)
    {
        const int sel = (snap.hasSnapshot && snap.hasInsert)
                            ? snap.insertSel
                            : autoEqLrInsertSelValue (slot);
        steps.push_back ({ autoEqLrInsertSelAddress(), (float) sel, true });
        steps.push_back ({ autoEqLrInsertOnAddress(), insertOn ? 1.0f : 0.0f, true });
    }
    else
    {
        const int bus = targetBusIndex + 1;
        const int sel = (snap.hasSnapshot && snap.hasInsert)
                            ? snap.insertSel
                            : autoEqBusInsertSelValue (slot);
        steps.push_back ({ autoEqBusInsertSelAddress (bus), (float) sel, true });
        steps.push_back ({ autoEqBusInsertOnAddress (bus), insertOn ? 1.0f : 0.0f, true });
    }

    return steps;
}

// Medição Dual: exige captura válida de L E R da saída selecionada.
inline bool autoEqDualMeasurementComplete (bool measuredL, bool measuredR)
{
    return measuredL && measuredR;
}

// Detalhe honesto do badge após a sequência FX: contagem de comandos enviados
// ou o endereço EXATO que falhou (OSC inativo/rejeitado).
inline juce::String autoEqDeskStatusFxDetail (int sentCount, int totalCount,
                                              const std::vector<juce::String>& failedAddresses)
{
    if (! failedAddresses.empty())
    {
        juce::String joined;

        for (size_t i = 0; i < failedAddresses.size(); ++i)
        {
            if (i > 0)
                joined << ", ";

            joined << failedAddresses[i];
        }

        return juce::String::fromUTF8 ("FALHOU ") + juce::String (failedAddresses.size())
               + "/" + juce::String (totalCount) + ": " + joined;
    }

    return juce::String (sentCount) + "/" + juce::String (totalCount)
           + juce::String::fromUTF8 (" comandos FX enviados");
}

// ============================================================================
// GEQ NATIVO das saídas (Main LR + Bus 1–6) — destino PRINCIPAL do AutoEQ.
// Confirmado por sonda em hardware real (MR18V2, fw 1.26, "MR18-Cajaba",
// 192.168.15.15:10024): {out}/eq/{on,mode}, {out}/geq/{banda} (float 0..1 =
// -15..+15 dB, linear, passo 0,5 dB, 0.5 = flat) e {out}/insert/on. O Slot FX
// (seção acima) fica como caminho secundário. Console X32/M32 é BLOQUEADO no
// destino nativo (autoEqNativeAllowedModel) — protocolo OSC diferente.
// ============================================================================

// Prefixo da saída: -1 = Main LR ("/lr"); 0..5 = Bus 1..6 ("/bus/1".."/bus/6").
inline juce::String autoEqOutputPrefix (int busIndex)
{
    return busIndex < 0 ? juce::String ("/lr")
                        : "/bus/" + juce::String (juce::jlimit (0, 5, busIndex) + 1);
}

// 31 sufixos nativos — MESMA ordem de kGeqFreqs, convenção X-Air
// (1k25, 1k6, 2k5, 3k15, 6k3, 12k5 — SEM ponto; DIFERE de
// autoEqFormatBandLabel, usado só para rótulos de UI).
inline juce::String autoEqNativeGeqBandSuffix (int band)
{
    static const char* const kSuffixes[31] = {
        "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160",
        "200", "250", "315", "400", "500", "630", "800", "1k", "1k25", "1k6",
        "2k", "2k5", "3k15", "4k", "5k", "6k3", "8k", "10k", "12k5", "16k",
        "20k"
    };

    if (band < 0 || band >= 31)
        return {};

    return juce::String (kSuffixes[band]);
}

inline juce::String autoEqNativeGeqAddress (int busIndex, int band)
{
    return autoEqOutputPrefix (busIndex) + "/geq/" + autoEqNativeGeqBandSuffix (band);
}

inline juce::String autoEqNativeEqOnAddress (int busIndex)
{
    return autoEqOutputPrefix (busIndex) + "/eq/on";
}

inline juce::String autoEqNativeEqModeAddress (int busIndex)
{
    return autoEqOutputPrefix (busIndex) + "/eq/mode";
}

inline juce::String autoEqNativeInsertOnAddress (int busIndex)
{
    return autoEqOutputPrefix (busIndex) + "/insert/on";
}

// Valores int de eq/mode: 0 = PEQ, 1 = GEQ, 2 = TEQ.
inline constexpr int kAutoEqNativeModePeq = 0;
inline constexpr int kAutoEqNativeModeGeq = 1;
inline constexpr int kAutoEqNativeModeTeq = 2;

// PEQ nativo não suporta 31 bandas → aplica como GEQ.
inline int autoEqNativeModeValueFor (AutoEqMode m)
{
    switch (m)
    {
        case AutoEqMode::TEQ: return kAutoEqNativeModeTeq;
        case AutoEqMode::PEQ:
        case AutoEqMode::GEQ:
        default:              return kAutoEqNativeModeGeq;
    }
}

// Conversão quantizada do GEQ nativo (passo 0,5 dB; flat = 0.5):
//   escrita: osc01 = round((db + 15) * 2) / 60
//   leitura: db    = osc01 * 30 - 15
inline float autoEqNativeGeqDbToOsc01 (float gainDb)
{
    const double clamped = juce::jlimit (-15.0, 15.0, (double) gainDb);
    return (float) (std::lround ((clamped + 15.0) * 2.0) / 60.0);
}

inline float autoEqNativeGeqOsc01ToDb (float osc01)
{
    return juce::jlimit (-15.0f, 15.0f, osc01) * 30.0f - 15.0f;
}

// Snapshot assíncrono do EQ nativo da saída (33 leituras: eq/on + eq/mode +
// 31 bandas). `complete` só quando as 33 chegaram — NUNCA presumir flat.
// O insert é lido à parte (aviso antes de medir; restaurado se desligado).
struct AutoEqNativeSnapshot
{
    int busIndex = -1;
    int eqOn = 0;
    int eqMode = kAutoEqNativeModeGeq;
    std::array<float, 31> gains {};        // osc01 como lido (0..1)
    int readCount = 0;                     // quantas das 33 posições chegaram
    bool complete = false;                 // readCount >= 33 (definido pela janela)
    bool hasInsert = false;
    bool insertOn = false;

    bool isComplete() const { return complete && readCount >= 33; }
};

// Passo de escrita OSC do GEQ nativo (endereço real + valor).
struct AutoEqNativeStep
{
    juce::String address;
    float value = 0.0f;
    bool asInt = false;
};

// Plano de APLICAR: 31 bandas (clamp +3/-15 dB, quantizado) → eq/mode
// (GEQ/TEQ) → eq/on = 1. Total = 33 passos.
inline std::vector<AutoEqNativeStep> autoEqBuildNativeApplySteps (int busIndex,
                                                                  AutoEqMode mode,
                                                                  const std::array<float, 31>& gainsDb,
                                                                  float maxBoostDb = kAutoEqBoostDefaultDb)
{
    std::vector<AutoEqNativeStep> steps;
    steps.reserve (33);

    // Reforço clampeado ao limite da faixa nativa (padrão +15 dB = teto OSC).
    const float boost = juce::jlimit (0.0f, kAutoEqBoostPhysicalMaxDb, maxBoostDb);

    for (int b = 0; b < 31; ++b)
    {
        // Limites do AutoEQ: corte até -15 dB, reforço até `maxBoostDb`.
        const float db = juce::jlimit (-kAutoEqCutDb, boost, gainsDb[(size_t) b]);
        steps.push_back ({ autoEqNativeGeqAddress (busIndex, b),
                           autoEqNativeGeqDbToOsc01 (db), false });
    }

    steps.push_back ({ autoEqNativeEqModeAddress (busIndex),
                       (float) autoEqNativeModeValueFor (mode), true });
    steps.push_back ({ autoEqNativeEqOnAddress (busIndex), 1.0f, true });

    return steps;
}

// Plano "ZERAR PARA MEDIR": 31 bandas flat (0.5) → eq/mode = GEQ → eq/on = 1.
inline std::vector<AutoEqNativeStep> autoEqBuildNativeFlatSteps (int busIndex)
{
    std::vector<AutoEqNativeStep> steps;
    steps.reserve (33);

    for (int b = 0; b < 31; ++b)
        steps.push_back ({ autoEqNativeGeqAddress (busIndex, b), 0.5f, false });

    steps.push_back ({ autoEqNativeEqModeAddress (busIndex), (float) kAutoEqNativeModeGeq, true });
    steps.push_back ({ autoEqNativeEqOnAddress (busIndex), 1.0f, true });

    return steps;
}

// Plano de RESTAURAR: 31 bandas (osc01 do snapshot) → eq/mode original →
// eq/on original. (O insert é restaurado à parte pela janela, se foi desligado
// para medir.) Usa o busIndex do próprio snapshot.
inline std::vector<AutoEqNativeStep> autoEqBuildNativeRestoreSteps (const AutoEqNativeSnapshot& snap)
{
    std::vector<AutoEqNativeStep> steps;
    steps.reserve (33);

    for (int b = 0; b < 31; ++b)
        steps.push_back ({ autoEqNativeGeqAddress (snap.busIndex, b),
                           juce::jlimit (0.0f, 1.0f, snap.gains[(size_t) b]), false });

    steps.push_back ({ autoEqNativeEqModeAddress (snap.busIndex), (float) snap.eqMode, true });
    steps.push_back ({ autoEqNativeEqOnAddress (snap.busIndex), (float) snap.eqOn, true });

    return steps;
}

// Serializa o snapshot para o AppSettings (recuperação pós-queda).
// Formato: "bus|eqOn|eqMode|readCount|g0,g1,...,g30|hasInsert|insertOn".
inline juce::String autoEqNativeSnapshotToString (const AutoEqNativeSnapshot& s)
{
    juce::String out = juce::String (s.busIndex) + "|" + juce::String (s.eqOn) + "|"
        + juce::String (s.eqMode) + "|" + juce::String (s.readCount) + "|";

    for (int b = 0; b < 31; ++b)
    {
        if (b > 0)
            out += ",";
        out += juce::String (s.gains[(size_t) b], 5);
    }

    out += "|" + juce::String (s.hasInsert ? 1 : 0) + "|" + juce::String (s.insertOn ? 1 : 0);
    return out;
}

inline AutoEqNativeSnapshot autoEqNativeSnapshotFromString (const juce::String& text)
{
    AutoEqNativeSnapshot s;
    const auto parts = juce::StringArray::fromTokens (text, "|", "");

    if (parts.size() < 6)
        return s;

    s.busIndex  = parts[0].getIntValue();
    s.eqOn      = parts[1].getIntValue();
    s.eqMode    = parts[2].getIntValue();
    s.readCount = parts[3].getIntValue();

    const auto gains = juce::StringArray::fromTokens (parts[4], ",", "");
    for (int b = 0; b < juce::jmin (31, gains.size()); ++b)
        s.gains[(size_t) b] = gains[b].getFloatValue();

    s.hasInsert = parts[5].getIntValue() != 0;
    s.insertOn  = parts.size() > 6 ? parts[6].getIntValue() != 0 : false;
    s.complete  = s.readCount >= 33;
    return s;
}

// Detalhe honesto da verificação nativa: contagem confirmada ou a lista EXATA
// de endereços divergentes/sem resposta (tolerância 0,25 dB aplicada pela
// janela antes de chamar isto).
inline juce::String autoEqNativeVerifyDetail (int confirmed, int total,
                                              const std::vector<juce::String>& divergent)
{
    if (divergent.empty())
        return juce::String (confirmed) + "/" + juce::String (total)
               + juce::String::fromUTF8 (" posições nativas confirmadas");

    juce::String joined;

    for (size_t i = 0; i < divergent.size(); ++i)
    {
        if (i > 0)
            joined << ", ";
        joined << divergent[i];
    }

    return juce::String::fromUTF8 ("DIVERGENTE/SEM RESPOSTA ") + juce::String (divergent.size())
           + "/" + juce::String (total) + ": " + joined;
}

// Console X32/M32 BLOQUEIA o destino nativo (protocolo OSC diferente da
// família X-Air/MR). Modelos vazios/desconhecidos passam (a janela trata com
// cautela), mas X32/M32/XL32/XVIP/WING/SQ são recusados.
inline bool autoEqNativeAllowedModel (const juce::String& consoleModel)
{
    const auto up = consoleModel.toUpperCase();
    static const char* const kBlocked[] = { "X32", "M32", "XL32", "XVIP", "WING", "SQ-" };

    for (const auto* b : kBlocked)
        if (up.contains (b))
            return false;

    return true;
}

// Destino do AutoEQ: GEQ nativo da saída (PRIMÁRIO/padrão) ou Slot FX
// (secundário, explícito).
enum class AutoEqDestination { NativeGEQ, SlotFX };

inline juce::String autoEqDestinationLabel (AutoEqDestination d)
{
    return d == AutoEqDestination::NativeGEQ
               ? juce::String::fromUTF8 ("GEQ da saída")
               : juce::String::fromUTF8 ("Slot FX");
}

inline AutoEqDeskStatus autoEqDeskStatusOnBypass (AutoEqDeskStatus lastApplied,
                                                  bool bypassOn, bool keepCorrection)
{
    if (bypassOn || ! keepCorrection)
        return AutoEqDeskStatus::RestoredPending;

    return lastApplied;
}

inline AutoEqDeskStatus autoEqDeskStatusOnReset (AutoEqDeskStatus lastApplied)
{
    return (lastApplied == AutoEqDeskStatus::Applied
            || lastApplied == AutoEqDeskStatus::SentUnconfirmed)
               ? AutoEqDeskStatus::RestoredPending
               : AutoEqDeskStatus::NotAppliedLocal;
}

inline AutoEqDeskStatus autoEqDeskStatusOnKeepChange (AutoEqDeskStatus lastApplied,
                                                      bool keepCorrection)
{
    return keepCorrection ? lastApplied : AutoEqDeskStatus::RestoredPending;
}

// Estado atual exibido no badge persistente da Etapa 4: combina o último
// resultado de Aplicar com bypass e "Manter correção ao sair".
inline AutoEqDeskStatus autoEqDeskStatusCurrent (AutoEqDeskStatus lastApplied,
                                                 bool bypassOn, bool keepCorrection)
{
    if (! keepCorrection)
        return AutoEqDeskStatus::RestoredPending;

    return autoEqDeskStatusOnBypass (lastApplied, bypassOn, keepCorrection);
}

enum class AutoEqApplyCloseAction { KeepAndClose, RestoreAndClose };

inline AutoEqApplyCloseAction autoEqApplyAndCloseAction (bool keepCorrection)
{
    return keepCorrection ? AutoEqApplyCloseAction::KeepAndClose
                          : AutoEqApplyCloseAction::RestoreAndClose;
}

struct AutoEqPhantomPlan
{
    bool sendOsc = false;     // true: envia o endereço auditado no canal escolhido
    int channel = -1;         // índice interno do canal (0..15)
    double value = 0.0;       // 1.0 = ligar, 0.0 = desligar
    bool unsupported = false; // firmware/canal sem suporte a +48V por OSC
    bool warning = true;      // sempre orientar conferência/manual (sem confirmação do firmware)
    juce::String address;     // vazio quando não envia
    juce::String message;     // aviso claro para a UI/status
};

// Plano do clique manual no botão 48V: decide se envia OSC (só canal com pré)
// e qual aviso exibir. Não executa I/O — o MainComponent envia via sendParam.
inline AutoEqPhantomPlan autoEqPlanPhantom (int rtaChannel, bool on)
{
    AutoEqPhantomPlan p;
    p.channel = rtaChannel;
    p.value = on ? 1.0 : 0.0;

    if (! autoEqRtaChannelHasPreamp (rtaChannel))
    {
        p.sendOsc = false;
        p.unsupported = true;
        p.warning = true;
        p.message = juce::String::fromUTF8 (
            "Canal RTA Aux estéreo (sem pré-amplificador): o firmware não suporta 48V por OSC.\n"
            "Ative o 48V manualmente na mesa ou no app oficial (canal físico 1–16).");
        return p;
    }

    p.sendOsc = true;
    p.address = paramAddress (rtaChannel, pPhantom);   // "/headamp/NN/phantom"
    p.warning = true;
    p.message = juce::String::fromUTF8 ("48V ")
                    + (on ? "enviado (" : "desligado (")
                    + p.address + (on ? " = 1)" : " = 0)")
                    + juce::String::fromUTF8 (
                        " — o firmware não confirma o estado; se o 48V não mudar, "
                        "ative/desative manualmente na mesa ou no app oficial.");
    return p;
}

// Snapshot isolado de EQ de uma saída (para restaurar ao fechar).
struct AutoEqEqSnapshot
{
    juce::String outputName;
    int busIndex = -1;
    bool eqOn = false;
    std::array<double, 31> geqGains {};   // 31 bandas GEQ
};

// ============================================================================
// Rótulos compactos das 31 bandas e layout em duas fileiras alternadas para
// a Etapa 4 (zero sobreposição de largura, mesmo na largura mínima da janela).
// ============================================================================
inline juce::String autoEqFormatBandLabel (int band)
{
    if (band < 0 || band >= 31)
        return {};

    // 20 Hz .. 20 kHz (31 bandas de 1/3 de oitava, alinhado a kGeqFreqs).
    static const char* const labels[31] = {
        "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160",
        "200", "250", "315", "400", "500", "630", "800", "1k", "1.25k", "1.6k",
        "2k", "2.5k", "3.15k", "4k", "5k", "6.3k", "8k", "10k", "12.5k", "16k",
        "20k"
    };
    return juce::String (labels[band]);
}

// Largura estimada (monoespaçada 9 pt) para o teste de colisão sem GUI.
inline int autoEqLabelEstimatedWidth (const juce::String& text)
{
    return text.length() * 6;
}

struct AutoEqBandLabelRect
{
    int band = 0;
    int x = 0, y = 0, w = 0, h = 0;
    int row = 0;              // 0 = fileira de cima, 1 = fileira de baixo
    juce::String text;
};

// Distribui 31 rótulos em 2 fileiras alternadas dentro de [areaX, areaX+areaW).
// Cada rótulo fica centralizado no centro da banda; a largura da célula é
// metade do espaçamento entre bandas (menos 2 px de folga), garantindo que
// rótulos da mesma fileira nunca se sobreponham.
inline std::vector<AutoEqBandLabelRect> autoEqLayoutBandLabels (int areaX, int areaY,
                                                                int areaW, int rowH,
                                                                int rowGap = 2)
{
    std::vector<AutoEqBandLabelRect> out;
    out.reserve (31);

    if (areaW <= 0 || rowH <= 0)
        return out;

    const double cell = (double) areaW / 31.0;
    const int sameRowCell = juce::jmax (0, (int) std::floor (cell * 2.0) - 2);

    const int left = areaX;
    const int right = areaX + areaW;

    for (int b = 0; b < 31; ++b)
    {
        AutoEqBandLabelRect r;
        r.band = b;
        r.row = b % 2;
        r.text = autoEqFormatBandLabel (b);
        r.w = juce::jmin (sameRowCell, 64);
        r.h = rowH;
        r.x = areaX + (int) std::lround (cell * (double) b + cell * 0.5) - r.w / 2;
        r.y = areaY + r.row * (rowH + rowGap);

        // Mantém o rótulo dentro da área (sem clipar nas bordas).
        r.x = juce::jlimit (left, juce::jmax (left, right - r.w), r.x);
        out.push_back (r);
    }

    // Resolve qualquer colisão causada pelo clamp de borda: por fileira,
    // empurra para a direita (passada direta) e depois para a esquerda
    // (passada reversa), garantindo x_i + w <= x_{i+1} dentro de [left, right].
    for (int row = 0; row < 2; ++row)
    {
        int prevRight = left;

        for (auto& r : out)
        {
            if (r.row != row)
                continue;

            if (r.x < prevRight)
                r.x = prevRight;

            prevRight = r.x + r.w;
        }

        int nextLeft = right;

        for (int i = (int) out.size() - 1; i >= 0; --i)
        {
            auto& r = out[(size_t) i];

            if (r.row != row)
                continue;

            if (r.x + r.w > nextLeft)
                r.x = juce::jmax (left, nextLeft - r.w);

            nextLeft = r.x;
        }
    }

    return out;
}

// ============================================================================
// Modelo do AutoEQ. ChangeBroadcaster para a janela reagir a mudanças.
// ============================================================================

class AutoEqModel : public juce::ChangeBroadcaster
{
public:
    AutoEqModel();

    // ---------- Saídas físicas ----------
    int numOutputs() const { return (int) outputs_.size(); }
    const AutoEqOutput& output (int i) const { return outputs_.getReference (juce::jlimit (0, (int) outputs_.size() - 1, i)); }
    AutoEqOutput& outputRef (int i) { return outputs_.getReference (juce::jlimit (0, (int) outputs_.size() - 1, i)); }

    // Índice da saída pelo busIndex (-1 = Main LR, 0..5 = Bus 1..6). -1 se não encontrado.
    int indexOfBus (int busIndex) const;

    // ---------- Canal RTA ----------
    int rtaChannel() const { return rtaChannel_; }
    void setRtaChannel (int ch);

    // ---------- Modo ----------
    AutoEqMode mode() const { return mode_; }
    void setMode (AutoEqMode m);

    // ---------- Ativo / medição ----------
    bool active() const { return active_; }
    void setActive (bool active);

    // ---------- Fila multi-saída ----------
    // Saídas na ordem da fila de medição (índices em outputs).
    const juce::Array<int>& queue() const { return queue_; }
    bool inQueue (int outputIndex) const;
    void addToQueue (int outputIndex);
    void removeFromQueue (int outputIndex);
    void clearQueue();

    // ---------- 31 bandas GEQ ----------
    double geqGain (int band) const;
    void setGeqGain (int band, double gainDb);

    // ---------- Limite de reforço (faixa nativa completa) ----------
    // Limite de reforço (dB) da correção AutoEQ: a faixa física COMPLETA do GEQ
    // da mesa, -15..+15 dB (padrão +15 dB — sem trava artificial em +3 dB; o
    // seletor "Reforço máx." da Etapa 4 foi removido). `setMaxBoostDb` mantém-se
    // como API de teste/integração. `reset()` NÃO o altera (como o modo).
    float maxBoostDb() const { return maxBoostDb_; }
    void setMaxBoostDb (float db);   // clampeia a [0, kAutoEqBoostPhysicalMaxDb]

    // ---------- Snapshot / restore ----------
    AutoEqEqSnapshot snapshotEq (int outputIndex) const;
    void restoreEq (int outputIndex, const AutoEqEqSnapshot& snap);

    // Reset padrão (abertura/reset): todas as saídas voltam a Full Range, HPF/
    // LPF desligados, 31 bandas GEQ zeradas E o Input (microfone) vai a Off
    // (-1): leitura/medição de microfone ficam bloqueadas até a escolha
    // explícita de um canal. Mantém o modo.
    void reset();

private:
    juce::Array<AutoEqOutput> outputs_;
    // Canal de medição (Input (microfone)): -1 = Off (padrão — bloqueia
    // leitura/medição até escolha explícita), 0..15 = canais físicos 1..16,
    // 16 = Aux estéreo (sem pré-amplificador).
    int rtaChannel_ = -1;
    AutoEqMode mode_ = AutoEqMode::GEQ;
    bool active_ = false;
    float maxBoostDb_ = kAutoEqBoostDefaultDb;   // limite de reforço (padrão +15 dB = faixa nativa)
    juce::Array<int> queue_;   // índices de outputs_ na ordem da fila

    void rebuildQueue();
};

// ============================================================================
// Gate do "Pink noise": só permite ligar o ruído rosa se houver ao menos uma
// saída selecionada — Main LR (busIndex -1) sempre conta; um Bus precisa estar
// ativo (enabled). Sem saída selecionada, o botão fica bloqueado com dica e,
// se a seleção for esvaziada com o ruído ativo, a janela desliga
// imediatamente com panicStopPinkNoise(). Pura e testável.
// ============================================================================
inline bool autoEqPinkNoiseGateOpen (const AutoEqModel& m, int selectedOutputIndex)
{
    if (m.numOutputs() <= 0)
        return false;

    if (selectedOutputIndex < 0 || selectedOutputIndex >= m.numOutputs())
        return false;

    const auto& out = m.output (selectedOutputIndex);
    return out.busIndex < 0 || out.enabled;   // Main LR ou Bus ativo
}
