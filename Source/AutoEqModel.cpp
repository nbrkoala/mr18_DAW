#include "AutoEqModel.h"

#include <cmath>

// Frequências centrais padrão das 31 bandas de 1/3 de oitava (20 Hz .. 20 kHz).
// Eram 30 entradas inicializando um array de 31 (a banda 30 ficava em 0 Hz).
const double kGeqFreqs[31] =
{
    20.0, 25.0, 31.5, 40.0, 50.0, 63.0, 80.0, 100.0, 125.0, 160.0,
    200.0, 250.0, 315.0, 400.0, 500.0, 630.0, 800.0, 1000.0, 1250.0, 1600.0,
    2000.0, 2500.0, 3150.0, 4000.0, 5000.0, 6300.0, 8000.0, 10000.0, 12500.0, 16000.0,
    20000.0
};

//==============================================================================
// AutoEqModeStore: modo PEQ|GEQ|TEQ por saída física (Main LR + Bus 1..6).
//==============================================================================
AutoEqModeStore::AutoEqModeStore()
{
    modes_.fill (AutoEqMode::GEQ);   // GEQ é o modo padrão do AutoEQ
}

AutoEqMode AutoEqModeStore::modeFor (int busIndex) const
{
    // Mapeia busIndex (-1..5) para o índice interno 0..6: -1 -> 0, 0 -> 1, ..., 5 -> 6.
    const int idx = busIndex < 0 ? 0 : busIndex + 1;

    if (idx < 0 || idx >= kNumOutputs)
        return AutoEqMode::GEQ;

    return modes_[(size_t) idx];
}

void AutoEqModeStore::setModeFor (int busIndex, AutoEqMode m)
{
    const int idx = busIndex < 0 ? 0 : busIndex + 1;

    if (idx < 0 || idx >= kNumOutputs)
        return;

    if (modes_[(size_t) idx] == m)
        return;

    modes_[(size_t) idx] = m;
    sendChangeMessage();
}

AutoEqModeStore& autoEqModeStore()
{
    static AutoEqModeStore store;
    return store;
}

juce::String autoEqGroupLabel (AutoEqOutput::Group g)
{
    switch (g)
    {
        case AutoEqOutput::Group::Sub:      return juce::String::fromUTF8 ("Sub");
        case AutoEqOutput::Group::Grave:    return juce::String::fromUTF8 ("Grave");
        case AutoEqOutput::Group::Medio:    return juce::String::fromUTF8 ("Médio");
        case AutoEqOutput::Group::Agudo:    return juce::String::fromUTF8 ("Agudo");
        case AutoEqOutput::Group::FullRange:
        default:                            return juce::String::fromUTF8 ("Full Range");
    }
}

AutoEqModel::AutoEqModel()
{
    // Etapa 1: lista apenas saídas físicas reais (Main LR + Aux 1–6 / Bus 1–6).
    outputs_.add (AutoEqOutput{ juce::String::fromUTF8 ("Main LR"), true, -1, true,
                                AutoEqOutput::Group::FullRange, false, 20.0, false, 20000.0, {} });

    for (int i = 0; i < 6; ++i)
    {
        AutoEqOutput o;
        o.name = juce::String::fromUTF8 ("Bus ") + juce::String (i + 1);
        o.busIndex = i;
        o.enabled = true;
        o.group = AutoEqOutput::Group::FullRange;
        o.hpfOn = false;
        o.hpfFreq = 20.0;        // HPF padrão = 20 Hz
        o.lpfOn = false;
        o.lpfFreq = 20000.0;     // LPF padrão = 20000 Hz
        o.geqGains.fill (0.0);
        outputs_.add (o);
    }

    rebuildQueue();
}

int AutoEqModel::indexOfBus (int busIndex) const
{
    for (int i = 0; i < numOutputs(); ++i)
        if (outputs_.getReference (i).busIndex == busIndex)
            return i;
    return -1;
}

void AutoEqModel::setRtaChannel (int ch)
{
    // -1 = Off (Input sem canal escolhido — leitura/medição bloqueadas);
    // 0..15 = canais físicos 1..16; 16 = Aux estéreo.
    rtaChannel_ = juce::jlimit (-1, 17, ch);
    sendChangeMessage();
}

void AutoEqModel::setMode (AutoEqMode m)
{
    mode_ = m;
    sendChangeMessage();
}

void AutoEqModel::setActive (bool active)
{
    active_ = active;
    sendChangeMessage();
}

bool AutoEqModel::inQueue (int outputIndex) const
{
    return queue_.contains (outputIndex);
}

void AutoEqModel::addToQueue (int outputIndex)
{
    if (outputIndex < 0 || outputIndex >= numOutputs())
        return;

    if (! queue_.contains (outputIndex))
        queue_.add (outputIndex);

    sendChangeMessage();
}

void AutoEqModel::removeFromQueue (int outputIndex)
{
    queue_.removeFirstMatchingValue (outputIndex);
    sendChangeMessage();
}

void AutoEqModel::clearQueue()
{
    queue_.clear();
    sendChangeMessage();
}

void AutoEqModel::rebuildQueue()
{
    // Fila inicial: todas as saídas físicas habilitadas, em ordem (Main LR primeiro).
    queue_.clear();
    for (int i = 0; i < numOutputs(); ++i)
        if (outputs_.getReference (i).enabled)
            queue_.add (i);
}

double AutoEqModel::geqGain (int band) const
{
    if (band < 0 || band >= 31)
        return 0.0;
    return outputs_.getReference (0).geqGains[(size_t) band];   // saída selecionada (Main LR por padrão)
}

void AutoEqModel::setGeqGain (int band, double gainDb)
{
    if (band < 0 || band >= 31)
        return;
    outputs_.getReference (0).geqGains[(size_t) band] = gainDb;
    sendChangeMessage();
}

void AutoEqModel::setMaxBoostDb (float db)
{
    // Clampeia ao teto físico OSC (+15 dB); padrão = faixa nativa (+15 dB).
    const float clamped = juce::jlimit (0.0f, kAutoEqBoostPhysicalMaxDb, db);

    if (std::abs (clamped - maxBoostDb_) > 0.0001f)   // tolerância (sem == float)
    {
        maxBoostDb_ = clamped;
        sendChangeMessage();
    }
}

AutoEqEqSnapshot AutoEqModel::snapshotEq (int outputIndex) const
{
    AutoEqEqSnapshot snap;
    if (outputIndex < 0 || outputIndex >= numOutputs())
        return snap;

    const auto& o = outputs_.getReference (outputIndex);
    snap.outputName = o.name;
    snap.busIndex = o.busIndex;
    snap.eqOn = true;   // placeholder: EQ ligado
    snap.geqGains = o.geqGains;
    return snap;
}

void AutoEqModel::restoreEq (int outputIndex, const AutoEqEqSnapshot& snap)
{
    if (outputIndex < 0 || outputIndex >= numOutputs())
        return;
    outputs_.getReference (outputIndex).geqGains = snap.geqGains;
    sendChangeMessage();
}

void AutoEqModel::reset()
{
    for (int i = 0; i < numOutputs(); ++i)
    {
        auto& o = outputs_.getReference (i);
        o.group = AutoEqOutput::Group::FullRange;
        o.hpfOn = false;
        o.hpfFreq = 20.0;        // HPF padrão = 20 Hz
        o.lpfOn = false;
        o.lpfFreq = 20000.0;     // LPF padrão = 20000 Hz
        o.geqGains.fill (0.0);
    }

    // Input (microfone) sempre volta a OFF: leitura/medição de microfone ficam
    // bloqueadas até a escolha explícita de um canal (abertura/reset/reentrada).
    rtaChannel_ = -1;

    rebuildQueue();
    sendChangeMessage();
}
