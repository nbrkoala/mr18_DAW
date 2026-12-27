// Testes das contas puras da aba MIXER: curva do fader X Air, escala dos
// medidores, formatação numérica e larguras do layout.
#include "MixerTheme.h"
#include "MixerWidgets.h"

#include <iostream>
#include <cmath>

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static bool near (float a, float b, float eps = 1.0e-3f)
{
    return std::abs (a - b) <= eps;
}

static juce::MouseEvent makeMouse (juce::Component& c, float y, int clicks, bool dragged)
{
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> pos { (float) c.getWidth() * 0.5f, y };

    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                            pos, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &c, &c, now, pos, now, clicks, dragged);
}

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    // Curva do fader X Air (mesma da mesa): pontos de ancoragem.
    check (near (MixerTheme::xairFaderToDb (0.75f), 0.0f), "0.75 -> 0 dB");
    check (near (MixerTheme::xairFaderToDb (1.0f), 10.0f), "1.0 -> +10 dB");
    check (near (MixerTheme::xairFaderToDb (0.5f), -10.0f), "0.5 -> -10 dB");
    check (near (MixerTheme::xairFaderToDb (0.25f), -30.0f), "0.25 -> -30 dB");
    check (near (MixerTheme::xairFaderToDb (0.0f), -90.0f), "0.0 -> -90 dB");

    // Ida e volta dB -> fader -> dB.
    for (float db : { -80.0f, -60.0f, -40.0f, -20.0f, -6.0f, 0.0f, 4.0f })
    {
        const float f = MixerTheme::dbToXairFader (db);
        check (near (MixerTheme::xairFaderToDb (f), db, 0.05f), "ida e volta dB");
        check (f >= 0.0f && f <= 1.0f, "fader dentro de 0..1");
    }

    // Escala dos medidores (faixa completa do fader: -90..+10 dB).
    check (near (MixerTheme::meterPosition (-90.0f), 0.0f), "fundo da escala");
    check (near (MixerTheme::meterPosition (10.0f), 1.0f), "topo da escala");
    check (near (MixerTheme::meterPosToDb (MixerTheme::meterPosition (-18.0f)), -18.0f), "escala e inversa");

    // O fader precisa alcançar os extremos da mesa: 0 = -inf e 1 = +10 dB.
    check (near (MixerTheme::xairFaderToDb (MixerTheme::dbToXairFader (-90.0f)), -90.0f), "fader chega ao fundo");
    check (near (MixerTheme::xairFaderToDb (MixerTheme::dbToXairFader (10.0f)), 10.0f), "fader chega ao topo (+10 dB)");

    // Formatação numérica.
    check (MixerTheme::formatDb (-90.0f).contains ("inf"), "-inf em silencio");
    check (MixerTheme::formatDb (-3.14f) == "-3.1", "dB com 1 casa");
    check (MixerTheme::formatClock (84.32) == "01:24.32", "relogio mm:ss.cc");
    check (MixerTheme::formatClock (0.0) == "00:00.00", "relogio zero");
    check (MixerTheme::formatClock (59.999) == "01:00.00", "arredonda centesimos");

    // Largura total das strips do briefing:
    // 16*82 + 15*6 = 1402; + 6 (gap) + 104 (AUX) = 1512.
    check (MixerTheme::mixerContentWidth == 1512, "largura total das strips");

    // Fader: mouseDown e mouseDrag precisam notificar (drag é o gesto que falhava).
    {
        FaderControl f;
        f.setBounds (0, 0, 34, 400);

        float last = -1.0f;
        int count = 0;
        f.onValueChange = [&] (float v) { last = v; ++count; };

        f.mouseDown (makeMouse (f, 200.0f, 1, false));
        check (count == 1, "fader: mouseDown notifica");
        check (last > 0.0f && last < 1.0f, "fader: mouseDown dentro de 0..1");

        const float v1 = last;
        f.mouseDrag (makeMouse (f, 100.0f, 1, true));
        check (count == 2, "fader: mouseDrag notifica");
        check (last > v1, "fader: arrastar para cima aumenta o valor");

        const float v2 = last;
        f.mouseDrag (makeMouse (f, 300.0f, 1, true));
        check (count == 3, "fader: segundo mouseDrag notifica");
        check (last < v2, "fader: arrastar para baixo diminui o valor");

        // Duplo clique = 0 dB (0.75 na escala X Air).
        f.mouseDoubleClick (makeMouse (f, 200.0f, 2, false));
        check (count == 4 && near (last, 0.75f), "fader: duplo clique = 0 dB");
    }

    // ---------------- Fader Flip / Sends-on-Faders (mapeamento puro) ----------------
    {
        using namespace FaderFlip;

        // Faixa de alvos: Main LR + 6 Bus + 4 FX = 11.
        check (kNumTargets == 11, "flip: 11 alvos");
        check (isValidTarget (kMainLr) && isValidTarget (kFirstBus) && isValidTarget (kLastBus)
                && isValidTarget (kFirstFx) && isValidTarget (kLastFx), "flip: alvos válidos");
        check (! isValidTarget (-1) && ! isValidTarget (kNumTargets), "flip: alvo inválido");
        check (isBus (3) && ! isBus (0) && ! isBus (7), "flip: isBus");
        check (isFx (7) && isFx (10) && ! isFx (6) && ! isFx (0), "flip: isFx");

        // Índice do send OSC coincide com MR18Osc::kMonitorTargets (1..10).
        check (oscSendIndex (kMainLr) == 0, "flip: Main LR -> send 0 (fader do canal)");
        check (oscSendIndex (1) == 1 && oscSendIndex (6) == 6, "flip: Bus 1..6 -> send 01..06");
        check (oscSendIndex (7) == 7 && oscSendIndex (10) == 10, "flip: FX 1..4 -> send 07..10");

        // Rótulos base.
        check (baseLabel (kMainLr) == "Main LR", "flip: rótulo Main LR");
        check (baseLabel (1) == "Bus 1" && baseLabel (6) == "Bus 6", "flip: rótulos Bus");
        check (baseLabel (7) == "FX 1" && baseLabel (10) == "FX 4", "flip: rótulos FX");

        // Apelido customizado (ex.: "Higor") substitui o rótulo base em Bus/FX;
        // Main LR nunca usa apelido; apelido vazio cai no rótulo base.
        check (labelWithAlias (1, "Higor") == "Higor", "flip: apelido Bus");
        check (labelWithAlias (8, "Buda") == "Buda", "flip: apelido FX");
        check (labelWithAlias (3, "") == "Bus 3", "flip: apelido vazio -> base");
        check (labelWithAlias (3, "   ") == "Bus 3", "flip: apelido espaços -> base");
        check (labelWithAlias (kMainLr, "X") == "Main LR", "flip: Main LR ignora apelido");

        // Contagem de alvos por grupo.
        int buses = 0, fxs = 0;
        for (int t = 0; t < kNumTargets; ++t) { if (isBus (t)) ++buses; if (isFx (t)) ++fxs; }
        check (buses == 6 && fxs == 4, "flip: 6 Bus + 4 FX");

        // Apelidos de exemplo do briefing.
        check (labelWithAlias (2, "Buda") == "Buda", "flip: apelido Buda");
        check (labelWithAlias (4, "Neuber") == "Neuber", "flip: apelido Neuber");
        check (labelWithAlias (5, "Danilo") == "Danilo", "flip: apelido Danilo");
        check (labelWithAlias (6, "Felipe") == "Felipe", "flip: apelido Felipe");
        check (labelWithAlias (6, "") == "Bus 6", "flip: Bus 6 sem apelido -> base");

        // Escrita OSC confirmada: Main LR, Bus 1..6 e FX 1..4 (todos os alvos
        // válidos). Nenhum FX 1..4 cai em local/referência; alvo fora da faixa
        // não tem escrita.
        check (hasConfirmedOscWrite (kMainLr), "flip: Main LR tem escrita OSC");
        for (int t = kFirstBus; t <= kLastBus; ++t)
            check (hasConfirmedOscWrite (t), "flip: Bus tem escrita OSC confirmada");
        for (int t = kFirstFx; t <= kLastFx; ++t)
            check (hasConfirmedOscWrite (t), "flip: FX tem escrita OSC confirmada");
        check (! hasConfirmedOscWrite (-1) && ! hasConfirmedOscWrite (kNumTargets),
               "flip: alvo inválido sem escrita OSC");
        check (! isLocalReference (kMainLr), "flip: Main LR nao e local/referencia");
        for (int t = kFirstBus; t <= kLastFx; ++t)
            check (! isLocalReference (t), "flip: Bus/FX 1..4 nao sao local/referencia");
        check (! isLocalReference (-1) && ! isLocalReference (kNumTargets),
               "flip: alvo invalido nao e local/referencia");
    }

    if (failures == 0)
        std::cout << "MixerMathTests: OK" << std::endl;

    return failures == 0 ? 0 : 1;
}
