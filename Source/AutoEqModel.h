#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>   // ChangeBroadcaster
#include "XAirParams.h"                // kNumChannels
#include <array>
#include <cmath>
#include <vector>

// Frequências centrais padrão das 31 bandas de 1/3 de oitava (25 Hz .. 20 kHz).
extern const double kGeqFreqs[31];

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
    double hpfFreq = 80.0;
    bool lpfOn = false;
    double lpfFreq = 16000.0;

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

    // ---------- Snapshot / restore ----------
    AutoEqEqSnapshot snapshotEq (int outputIndex) const;
    void restoreEq (int outputIndex, const AutoEqEqSnapshot& snap);

    // Reset padrão (abertura/reset): todas as saídas voltam a Full Range, HPF/
    // LPF desligados e 31 bandas GEQ zeradas. Mantém canal RTA e modo.
    void reset();

private:
    juce::Array<AutoEqOutput> outputs_;
    int rtaChannel_ = 16;   // canal 17 (aux estéreo / candidato a RTA) por padrão
    AutoEqMode mode_ = AutoEqMode::GEQ;
    bool active_ = false;
    juce::Array<int> queue_;   // índices de outputs_ na ordem da fila

    void rebuildQueue();
};
