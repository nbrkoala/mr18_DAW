#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

using namespace juce;

constexpr int kNumChannels = 18;   // interno 18; 17/18 = um aux estereo (nao dois monos)
constexpr int kNumInputChannels = 17;   // 16 mono + canal 17 (estereo aux 17/18) = 1..16 + stereo

// Parâmetros de cada canal que o app controla na MR18.
enum ParamId
{
    pGain = 0, pPhantom, pInvert, pLcOn, pLcFreq,
    pGateOn, pGateThr, pGateRange, pGateAtk, pGateHold, pGateRel,
    pDynOn, pDynThr, pDynRatio, pDynKnee, pDynMgain, pDynAtk, pDynRel, pDynMix, pDynAuto,
    pEqOn,
    pEqBase,                         // 4 bandas x 4 campos (tipo, frequência, ganho, Q)
    kNumParams = pEqBase + 16
};

enum EqField { eqType = 0, eqFreq, eqGain, eqQ };

inline int eqParam (int band, int field) { return pEqBase + band * 4 + field; }   // band: 0..3

// Como o valor real (dB, Hz, ms...) vira o número que a mesa espera.
enum class Conv { Int, Lin, Log, QLog };

struct ParamDef
{
    const char* tail;   // fim do endereço OSC
    bool headamp;       // true: /headamp/NN/..., false: /ch/NN/...
    Conv conv;
    double lo, hi, def;
};

// ATENÇÃO: endereços e escalas seguem a documentação OSC da X Air como eu a conheço.
// Se algum controle não responder na mesa, confira o endereço aqui.
inline const ParamDef& paramDef (int id)
{
    static const ParamDef defs[kNumParams] =
    {
        { "gain",          true,  Conv::Lin,  -12.0,    60.0,   20.0 },   // 0  ganho do pré
        { "phantom",       true,  Conv::Int,    0.0,     1.0,    0.0 },   // 1  +48 V
        { "preamp/invert", false, Conv::Int,    0.0,     1.0,    0.0 },   // 2  fase
        { "preamp/hpon",   false, Conv::Int,    0.0,     1.0,    0.0 },   // 3  low cut ligado
        { "preamp/hpf",    false, Conv::Log,   20.0,   400.0,   80.0 },   // 4  low cut freq
        { "gate/on",       false, Conv::Int,    0.0,     1.0,    0.0 },   // 5
        { "gate/thr",      false, Conv::Lin,  -80.0,     0.0,  -80.0 },   // 6
        { "gate/range",    false, Conv::Lin,    3.0,    60.0,   60.0 },   // 7
        { "gate/attack",   false, Conv::Lin,    0.0,   120.0,   10.0 },   // 8
        { "gate/hold",     false, Conv::Log,   0.02,  2000.0,   50.0 },   // 9
        { "gate/release",  false, Conv::Log,    5.0,  4000.0,  250.0 },   // 10
        { "dyn/on",        false, Conv::Int,    0.0,     1.0,    0.0 },   // 11
        { "dyn/thr",       false, Conv::Lin,  -60.0,     0.0,    0.0 },   // 12
        { "dyn/ratio",     false, Conv::Int,    0.0,    11.0,    6.0 },   // 13 índice da lista de ratios
        { "dyn/knee",      false, Conv::Lin,    0.0,     5.0,    0.0 },   // 14
        { "dyn/mgain",     false, Conv::Lin,    0.0,    24.0,    0.0 },   // 15 makeup
        { "dyn/attack",    false, Conv::Lin,    0.0,   120.0,   10.0 },   // 16
        { "dyn/release",   false, Conv::Log,    5.0,  4000.0,  150.0 },   // 17
        { "dyn/mix",       false, Conv::Lin,    0.0,   100.0,  100.0 },   // 18
        { "dyn/auto",      false, Conv::Int,    0.0,     1.0,    0.0 },   // 19  Auto Attack/Release
        { "eq/on",         false, Conv::Int,    0.0,     1.0,    1.0 },   // 20
        { "eq/1/type",     false, Conv::Int,    0.0,     5.0,    2.0 },   // 20
        { "eq/1/f",        false, Conv::Log,   20.0, 20000.0,  100.0 },   // 21
        { "eq/1/g",        false, Conv::Lin,  -15.0,    15.0,    0.0 },   // 22
        { "eq/1/q",        false, Conv::QLog,   0.3,    10.0,    2.0 },   // 23
        { "eq/2/type",     false, Conv::Int,    0.0,     5.0,    2.0 },   // 24
        { "eq/2/f",        false, Conv::Log,   20.0, 20000.0,  400.0 },   // 25
        { "eq/2/g",        false, Conv::Lin,  -15.0,    15.0,    0.0 },   // 26
        { "eq/2/q",        false, Conv::QLog,   0.3,    10.0,    2.0 },   // 27
        { "eq/3/type",     false, Conv::Int,    0.0,     5.0,    2.0 },   // 28
        { "eq/3/f",        false, Conv::Log,   20.0, 20000.0, 2000.0 },   // 29
        { "eq/3/g",        false, Conv::Lin,  -15.0,    15.0,    0.0 },   // 30
        { "eq/3/q",        false, Conv::QLog,   0.3,    10.0,    2.0 },   // 31
        { "eq/4/type",     false, Conv::Int,    0.0,     5.0,    2.0 },   // 32
        { "eq/4/f",        false, Conv::Log,   20.0, 20000.0, 8000.0 },   // 33
        { "eq/4/g",        false, Conv::Lin,  -15.0,    15.0,    0.0 },   // 34
        { "eq/4/q",        false, Conv::QLog,   0.3,    10.0,    2.0 },   // 35
    };

    return defs[jlimit (0, (int) kNumParams - 1, id)];
}

// valor real -> número de 0 a 1 que a mesa espera
inline float toOsc01 (const ParamDef& d, double x)
{
    double v = 0.0;

    switch (d.conv)
    {
        case Conv::Lin:  v = (x - d.lo) / (d.hi - d.lo); break;
        case Conv::Log:  v = std::log (jmax (x, d.lo) / d.lo) / std::log (d.hi / d.lo); break;
        case Conv::QLog: v = (1.0 - std::log10 (jlimit (d.lo, d.hi, x))) / 1.5; break;
        case Conv::Int:  v = (x - d.lo) / (d.hi - d.lo); break; // treat Int as linear 0..1
        default: break;
    }

    return (float) jlimit (0.0, 1.0, v);
}

// número de 0 a 1 da mesa -> valor real
inline double fromOsc01 (const ParamDef& d, float f)
{
    const double v = jlimit (0.0f, 1.0f, f);

    switch (d.conv)
    {
        case Conv::Lin:  return d.lo + v * (d.hi - d.lo);
        case Conv::Log:  return d.lo * std::pow (d.hi / d.lo, v);
        case Conv::QLog: return std::pow (10.0, 1.0 - 1.5 * v);
        case Conv::Int:  return d.lo + v * (d.hi - d.lo); // treat Int as linear
        default:         return v;
    }
}

inline String paramAddress (int ch, int id)
{
    const auto n = String (ch + 1).paddedLeft ('0', 2);
    const auto& d = paramDef (id);
    return d.headamp ? "/headamp/" + n + "/" + d.tail
                     : "/ch/" + n + "/" + d.tail;
}

// Endereço recebido da mesa -> (canal, parâmetro). Devolve -1 se não for um parâmetro conhecido.
inline int paramFromAddress (const String& address, int& ch)
{
    auto parts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "ch","01","gate","thr"

    if (parts.size() < 3)
        return -1;

    const bool headamp = (parts[0] == "headamp");

    if (! headamp && parts[0] != "ch")
        return -1;

    if (parts[1].length() > 6)
        return -1;   // token absurdo: atoi estouraria signed (UB)

    ch = parts[1].getIntValue() - 1;

    if (ch < 0 || ch >= kNumChannels)
        return -1;

    String tail = parts[2];

    for (int i = 3; i < parts.size(); ++i)
        tail << "/" << parts[i];

    for (int id = 0; id < kNumParams; ++id)
        if (paramDef (id).headamp == headamp && tail == paramDef (id).tail)
            return id;

    return -1;
}
