// Testes do AutoEQ (31 bandas / multi-saída): ordem/registro do menu, sincronia
// PEQ/GEQ/TEQ, fallback manual, fila multi-saída, Auto-Gain/clip e snapshot/
// restore mantendo canal RTA mutado. Camadas puras (sem GUI/OSC/socket).
#include "AutoEqModel.h"
#include "PinkNoise.h"
#include "AutoEqEngine.h"

#include <iostream>
#include <cmath>
#include <algorithm>

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static bool near (double a, double b, double eps = 0.001)
{
    return std::abs (a - b) <= eps;
}

// ============================================================================
// Teste 1: Ordem/registro do menu AutoEQ (abaixo de Configurações, acima de
// Services). A ordem dos itens vem de AutoEqMenu::itemOrder() — a mesma fonte
// que o Main.cpp usa para montar appMenuExtras().
// ============================================================================
static void testMenuOrder()
{
    const auto order = AutoEqMenu::itemOrder();

    check (order.size() == 2, "menu da aplicação: 2 itens extras");
    check (order[0] == juce::String::fromUTF8 ("Configurações"), "1º item = Configurações");
    check (order[1] == juce::String::fromUTF8 ("AutoEQ"), "2º item = AutoEQ (abaixo de Configurações, acima de Services)");

    // IDs: AutoEQ (169) não colide com os menus existentes (100..168) e vem
    // depois de Configurações (104).
    check (AutoEqMenu::kIdAutoEq == 169, "ID AutoEQ = 169");
    check (AutoEqMenu::kIdAutoEq > 168, "ID AutoEQ não colide com IDs existentes (100-168)");
    check (AutoEqMenu::kIdSettings == 104, "ID Configurações = 104");
    check (AutoEqMenu::kIdSettings < AutoEqMenu::kIdAutoEq, "Configurações antes do AutoEQ");
}

// ============================================================================
// Teste 2: Sincronia PEQ/GEQ/TEQ — modo e 31 bandas.
// ============================================================================
static void testModeAndBands()
{
    AutoEqModel model;

    check (model.mode() == AutoEqMode::GEQ, "modo padrão é GEQ");

    model.setMode (AutoEqMode::PEQ);
    check (model.mode() == AutoEqMode::PEQ, "modo PEQ definido");

    model.setMode (AutoEqMode::TEQ);
    check (model.mode() == AutoEqMode::TEQ, "modo TEQ definido");

    model.setMode (AutoEqMode::GEQ);
    check (model.mode() == AutoEqMode::GEQ, "modo GEQ restaurado");

    // 31 bandas começam a 0.0.
    for (int b = 0; b < 31; ++b)
        check (near (model.geqGain (b), 0.0), "ganho GEQ inicial é 0");

    model.setGeqGain (5, 3.5);
    check (near (model.geqGain (5), 3.5), "ganho GEQ banda 5 = 3.5 dB");

    model.setGeqGain (30, -12.0);
    check (near (model.geqGain (30), -12.0), "ganho GEQ banda 30 = -12 dB");

    // Fora de range não altera nada.
    model.setGeqGain (-1, 99.0);
    model.setGeqGain (31, 99.0);
    check (near (model.geqGain (0), 0.0), "fora de range não altera banda 0");
    check (near (model.geqGain (30), -12.0), "fora de range não altera banda 30");
}

// ============================================================================
// Teste 3: Saídas físicas (Main LR + Bus 1–6), grupos, HPF/LPF.
// ============================================================================
static void testOutputsAndGroups()
{
    AutoEqModel model;

    check (model.numOutputs() == 7, "7 saídas físicas (Main LR + 6 Bus)");
    check (model.output (0).name == "Main LR", "saída 0 = Main LR");
    check (model.output (0).busIndex == -1, "Main LR tem busIndex -1");
    check (model.output (1).name == "Bus 1", "saída 1 = Bus 1");
    check (model.output (1).busIndex == 0, "Bus 1 tem busIndex 0");
    check (model.output (6).name == "Bus 6", "saída 6 = Bus 6");
    check (model.output (6).busIndex == 5, "Bus 6 tem busIndex 5");

    // Grupo padrão: Full Range.
    check (model.output (0).group == AutoEqOutput::Group::FullRange, "grupo padrão Full Range");

    // HPF/LPF desligados por padrão em Full Range.
    check (! model.output (0).hpfOn, "HPF desligado por padrão");
    check (! model.output (0).lpfOn, "LPF desligado por padrão");

    // Alterar grupo e HPF/LPF.
    auto& out = model.outputRef (1);
    out.group = AutoEqOutput::Group::Sub;
    out.hpfOn = true;
    out.hpfFreq = 50.0;
    out.lpfOn = true;
    out.lpfFreq = 5000.0;

    check (model.output (1).group == AutoEqOutput::Group::Sub, "grupo Sub definido");
    check (model.output (1).hpfOn, "HPF ligado");
    check (near (model.output (1).hpfFreq, 50.0), "HPF freq = 50 Hz");
    check (model.output (1).lpfOn, "LPF ligado");
    check (near (model.output (1).lpfFreq, 5000.0), "LPF freq = 5000 Hz");

    // indexOfBus.
    check (model.indexOfBus (-1) == 0, "indexOfBus(-1) = Main LR");
    check (model.indexOfBus (0) == 1, "indexOfBus(0) = Bus 1");
    check (model.indexOfBus (5) == 6, "indexOfBus(5) = Bus 6");
    check (model.indexOfBus (99) == -1, "indexOfBus(99) = -1");
}

// ============================================================================
// Teste 4: Canal RTA.
// ============================================================================
static void testRtaChannel()
{
    AutoEqModel model;

    check (model.rtaChannel() == 16, "canal RTA padrão = 16 (aux estéreo)");

    model.setRtaChannel (8);
    check (model.rtaChannel() == 8, "canal RTA = 8");

    model.setRtaChannel (-5);
    check (model.rtaChannel() == 0, "canal RTA clampeado a 0");

    model.setRtaChannel (100);
    check (model.rtaChannel() == 17, "canal RTA clampeado a 17");
}

// ============================================================================
// Teste 5: Fila multi-saída.
// ============================================================================
static void testQueue()
{
    AutoEqModel model;

    check (model.queue().size() == 7, "fila inicial com 7 saídas");

    model.clearQueue();
    check (model.queue().size() == 0, "fila limpa");

    model.addToQueue (0);
    model.addToQueue (2);
    model.addToQueue (6);
    check (model.queue().size() == 3, "fila com 3 saídas");
    check (model.inQueue (0), "saída 0 na fila");
    check (model.inQueue (2), "saída 2 na fila");
    check (model.inQueue (6), "saída 6 na fila");
    check (! model.inQueue (1), "saída 1 não está na fila");

    model.removeFromQueue (2);
    check (model.queue().size() == 2, "removeu saída 2 da fila");
    check (! model.inQueue (2), "saída 2 não está mais na fila");

    model.addToQueue (99);
    check (model.queue().size() == 2, "índice inválido não adicionado");
}

// ============================================================================
// Teste 6: Snapshot / restore de EQ por saída (mantém canal RTA mutado — verificado no modelo).
// ============================================================================
static void testSnapshotRestore()
{
    AutoEqModel model;

    model.setGeqGain (3, 6.0);
    model.setGeqGain (10, -4.0);

    auto snap = model.snapshotEq (0);
    check (snap.outputName == "Main LR", "snapshot nome = Main LR");
    check (snap.busIndex == -1, "snapshot busIndex = -1");
    check (near (snap.geqGains[(size_t) 3], 6.0), "snapshot ganho banda 3 = 6 dB");
    check (near (snap.geqGains[(size_t) 10], -4.0), "snapshot ganho banda 10 = -4 dB");

    // Modifica e restaura.
    model.setGeqGain (3, 0.0);
    model.setGeqGain (10, 0.0);
    check (near (model.geqGain (3), 0.0), "ganho banda 3 zerado");
    check (near (model.geqGain (10), 0.0), "ganho banda 10 zerado");

    model.restoreEq (0, snap);
    check (near (model.geqGain (3), 6.0), "restaurado ganho banda 3 = 6 dB");
    check (near (model.geqGain (10), -4.0), "restaurado ganho banda 10 = -4 dB");

    // Índice inválido não quebra.
    auto snapBad = model.snapshotEq (-1);
    check (snapBad.outputName.isEmpty(), "snapshot índice inválido vazio");
    model.restoreEq (-1, snap);
    check (near (model.geqGain (3), 6.0), "restaure índice inválido não altera");
}

// ============================================================================
// Teste 7: Gerador de ruído rosa Paul Kellet — determinístico, nível, fade, panic.
// ============================================================================
static void testPinkNoise()
{
    PinkNoiseGenerator noise;
    PinkNoiseGenerator noise2;

    // Gerador começa desligado: não gera nada até ser habilitado.
    check (! noise.isEnabled() && ! noise.isActive(), "ruído rosa começa desligado");
    check (noise.nextSample() == 0.0f, "ruído rosa desligado devolve silêncio exato");

    // Determinístico com seed fixo: duas instâncias habilitadas geram a mesma sequência.
    noise.setLevel (1.0f);
    noise2.setLevel (1.0f);
    noise.setEnabled (true, 0.0);
    noise2.setEnabled (true, 0.0);

    bool same = true;
    for (int i = 0; i < 1000; ++i)
        if (noise.nextSample() != noise2.nextSample())
            same = false;
    check (same, "ruído rosa determinístico com seed fixo");

    // Nível afeta a amplitude.
    noise.setLevel (0.0f);
    float maxZero = 0.0f;
    for (int i = 0; i < 1000; ++i)
        maxZero = std::max (maxZero, std::abs (noise.nextSample()));
    check (maxZero == 0.0f, "nível 0 = silêncio");

    noise.setLevel (1.0f);
    float maxFull = 0.0f;
    for (int i = 0; i < 1000; ++i)
        maxFull = std::max (maxFull, std::abs (noise.nextSample()));
    check (maxFull > 0.0f, "nível 1 = sinal não nulo");

    // Panic mute silencia imediatamente.
    noise.panicMute();
    float maxPanic = 0.0f;
    for (int i = 0; i < 1000; ++i)
        maxPanic = std::max (maxPanic, std::abs (noise.nextSample()));
    check (maxPanic == 0.0f, "panic mute = silêncio");
}

// ============================================================================
// Teste 7b: stop()/setEnabled(false) — fade-out curto (20-50 ms) determinístico
// por amostra; ao atingir silêncio (<= 1e-5f) força ganho 0.0f e para de gerar.
// ============================================================================
static void testPinkNoiseStopFadeOut()
{
    // Duas instâncias idênticas: o fade-out deve ser bit-a-bit determinístico.
    PinkNoiseGenerator a, b;
    a.setLevel (0.5f);
    b.setLevel (0.5f);
    a.setEnabled (true, 0.0);
    b.setEnabled (true, 0.0);
    check (a.isEnabled() && a.isActive(), "habilitado apos setEnabled(true)");
    check (near (a.currentGain(), 1.0), "ganho 1 apos habilitar sem fade");

    // Aquece o filtro para ambos.
    for (int i = 0; i < 200; ++i)
    {
        a.nextSample();
        b.nextSample();
    }

    // stop() padrão: fade-out de 30 ms @ 48 kHz = 1440 amostras.
    a.stop();
    b.stop();

    check (! a.isEnabled(), "stop() desabilita imediatamente");
    check (a.isFading(), "stop() dispara fade-out");

    int steps = 0;
    bool same = true;

    while (a.isActive() && steps < 20000)
    {
        const float sa = a.nextSample();
        const float sb = b.nextSample();

        if (sa != sb)
            same = false;

        ++steps;
    }

    check (same, "fade-out determinístico por amostra (duas instâncias iguais)");
    check (! a.isActive(), "fade-out termina e desativa o gerador");
    check (! a.isFading(), "fade-out concluído (isFading false)");
    check (a.currentGain() == 0.0f, "ganho forçado a 0.0f ao atingir silêncio");
    check (steps >= 1000 && steps <= 2400, "fade-out curto (20-50 ms a 48 kHz)");

    // Depois de zerar, não volta a gerar nunca mais (mesmo com nível alto).
    a.setLevel (1.0f);
    b.setLevel (1.0f);
    bool stayedZero = true;

    for (int i = 0; i < 20000; ++i)
    {
        if (a.nextSample() != 0.0f)
            stayedZero = false;
    }

    check (stayedZero, "após o fade-out o sinal fica exatamente zero (não volta a gerar)");
    check (a.currentGain() == 0.0f, "ganho permanece 0.0f depois do fade-out");

    // setEnabled(false) é equivalente a stop() (alias).
    PinkNoiseGenerator c;
    c.setLevel (0.5f);
    c.setEnabled (true, 0.0);
    c.setEnabled (false, 0.03);

    int stepsC = 0;

    while (c.isActive() && stepsC < 20000)
    {
        c.nextSample();
        ++stepsC;
    }

    check (! c.isActive() && c.currentGain() == 0.0f, "setEnabled(false) leva a zero");
    check (stepsC >= 1000 && stepsC <= 2400, "setEnabled(false) usa fade-out curto");

    bool zeroC = true;

    for (int i = 0; i < 10000; ++i)
        if (c.nextSample() != 0.0f)
            zeroC = false;

    check (zeroC, "setEnabled(false) para completamente a geração");
}

// ============================================================================
// Teste 7c: panicMute() zera no mesmo bloco.
// ============================================================================
static void testPinkNoisePanicMute()
{
    PinkNoiseGenerator noise;
    noise.setLevel (0.8f);
    noise.setEnabled (true, 0.0);

    float peak = 0.0f;
    for (int i = 0; i < 200; ++i)
        peak = std::max (peak, std::abs (noise.nextSample()));
    check (peak > 0.0f, "sinal ativo antes do panicMute");

    noise.panicMute();

    // No mesmo bloco (primeira amostra após panicMute) já é silêncio exato.
    check (noise.nextSample() == 0.0f, "panicMute zera na primeira amostra (mesmo bloco)");
    check (! noise.isActive(), "panicMute deixa o gerador inativo");
    check (! noise.isEnabled(), "panicMute desabilita o gerador");
    check (! noise.isFading(), "panicMute cancela fade em andamento");
    check (noise.currentGain() == 0.0f, "panicMute zera o ganho corrente");
    check (noise.level() == 0.0f, "panicMute zera o nível");

    bool allZero = true;
    for (int i = 0; i < 10000; ++i)
        if (noise.nextSample() != 0.0f)
            allZero = false;
    check (allZero, "panicMute mantém silêncio total depois");

    // panicMute também interrompe um fade-out em andamento.
    PinkNoiseGenerator f;
    f.setLevel (0.8f);
    f.setEnabled (true, 0.0);
    f.nextSample();
    f.stop (0.05);          // fade-out de 50 ms
    f.nextSample();         // no meio do fade
    f.panicMute();
    check (f.nextSample() == 0.0f, "panicMute no meio do fade zera imediatamente");
    check (! f.isActive() && f.currentGain() == 0.0f, "panicMute no meio do fade para tudo");
}

// ============================================================================
// Teste 7d: rotina usada por AutoEqWindow::closeButtonPressed() — o botão X
// nunca deixa o ruído rosa ativo.
// ============================================================================
static void testCloseButtonSilencesPinkNoise()
{
    PinkNoiseGenerator noise;
    noise.setLevel (0.7f);
    noise.setEnabled (true, 0.0);
    noise.nextSample();
    check (noise.isActive(), "ruído ativo antes de fechar");

    const bool silent = autoEqCloseButtonSilence (noise);

    check (silent, "closeButtonPressed garante ruído inativo");
    check (! noise.isActive(), "closeButtonPressed: ruído NÃO fica ativo");
    check (! noise.isEnabled() && ! noise.isFading(), "closeButtonPressed: desligado sem fade");
    check (noise.currentGain() == 0.0f, "closeButtonPressed: ganho 0");
    check (noise.nextSample() == 0.0f, "closeButtonPressed: silêncio no mesmo bloco");

    bool allZero = true;
    for (int i = 0; i < 4096; ++i)
        if (noise.nextSample() != 0.0f)
            allZero = false;
    check (allZero, "closeButtonPressed: silêncio persiste após fechar");
}

// ============================================================================
// Teste 8: AutoEqEngine — RTA e medição (placeholders funcionais).
// ============================================================================
static void testEngine()
{
    AutoEqModel model;
    PinkNoiseGenerator noise;
    AutoEqEngine engine (model, noise);

    check (! engine.isMeasuring(), "engine não está medindo inicialmente");

    // Analyze block com silêncio não quebra.
    float silence[1024] = { 0.0f };
    engine.analyzeBlock (silence, 1024, 48000.0);

    // Níveis iniciais são muito baixos (silêncio).
    bool allMin = true;
    for (int b = 0; b < 31; ++b)
        if (engine.rtaLevels()[(size_t) b] > -80.0f)
            allMin = false;
    check (allMin, "silêncio → níveis de banda muito baixos");

    // Medição de saída válida.
    auto m = engine.measureOutput (0, 0.001);
    check (m.ok, "medição saída 0 ok");
    check (m.outputName == "Main LR", "medição nome = Main LR");
    check (m.busIndex == -1, "medição busIndex = -1");

    // Correção limitada a ±15 dB.
    bool withinLimit = true;
    for (int b = 0; b < 31; ++b)
        if (m.correctionDb[(size_t) b] < -15.0f || m.correctionDb[(size_t) b] > 15.0f)
            withinLimit = false;
    check (withinLimit, "correção limitada a ±15 dB");

    // Medição de saída inválida.
    auto mBad = engine.measureOutput (99, 0.001);
    check (! mBad.ok, "medição saída inválida falha");

    // Auto-Gain (não trava, não aloca na audio thread).
    auto ag = engine.runAutoGain (48000.0, 0.01);
    check (ag.ok, "Auto-Gain ok");
    check (! engine.isMeasuring(), "engine parou após Auto-Gain");

    engine.stop();
    check (! engine.isMeasuring(), "stop() para a medição");

    // Detecção de clip: sinal de pico 1.0 dispara o flag de clip no analyzeBlock.
    float loud[256];
    for (int i = 0; i < 256; ++i)
        loud[i] = (i % 2 == 0) ? 1.0f : -1.0f;

    engine.analyzeBlock (loud, 256, 48000.0);
    check (engine.clipped(), "pico 1.0 dispara clip");

    // Sinal frio limpa o caminho (novo motor).
    AutoEqEngine engine2 (model, noise);
    float quiet[256];
    for (int i = 0; i < 256; ++i)
        quiet[i] = 0.01f * ((i % 2 == 0) ? 1.0f : -1.0f);
    engine2.analyzeBlock (quiet, 256, 48000.0);
    check (! engine2.clipped(), "sinal frio não dispara clip");
}

// ============================================================================
// Teste 9: Sincronia PEQ|GEQ|TEQ via autoEqModeStore (painel de EQ <-> AutoEQ).
// ============================================================================
static void testModeStoreSync()
{
    auto& store = autoEqModeStore();

    // Padrão: GEQ em todas as saídas (Main LR + Bus 1..6).
    check (store.modeFor (-1) == AutoEqMode::GEQ, "store padrão Main LR = GEQ");
    check (store.modeFor (0) == AutoEqMode::GEQ, "store padrão Bus 1 = GEQ");
    check (store.modeFor (5) == AutoEqMode::GEQ, "store padrão Bus 6 = GEQ");

    // Troca no "painel de EQ" reflete no "AutoEQ" (mesmo singleton).
    store.setModeFor (-1, AutoEqMode::TEQ);
    check (store.modeFor (-1) == AutoEqMode::TEQ, "store Main LR = TEQ após troca");

    store.setModeFor (2, AutoEqMode::PEQ);
    check (store.modeFor (2) == AutoEqMode::PEQ, "store Bus 3 = PEQ após troca");
    check (store.modeFor (-1) == AutoEqMode::TEQ, "store Main LR não afeta Bus 3");

    // Índice fora da faixa é ignorado.
    store.setModeFor (99, AutoEqMode::PEQ);
    check (store.modeFor (5) == AutoEqMode::GEQ, "índice inválido não altera Bus 6");

    // Restaura padrões para outros testes.
    store.setModeFor (-1, AutoEqMode::GEQ);
    store.setModeFor (2, AutoEqMode::GEQ);
}

// ============================================================================
// Teste 10: Fallback manual — mapeamento dos 3 botões.
// ============================================================================
static void testManualFallback()
{
    check (autoEqFallbackAction (1) == AutoEqFallbackAction::Proceed,     "botão 1 = Prosseguir");
    check (autoEqFallbackAction (2) == AutoEqFallbackAction::UseNativePeq, "botão 2 = PEQ nativo");
    check (autoEqFallbackAction (3) == AutoEqFallbackAction::Cancel,      "botão 3 = Cancelar");
    check (autoEqFallbackAction (0) == AutoEqFallbackAction::Cancel,      "inválido = Cancelar");
    check (autoEqFallbackAction (-1) == AutoEqFallbackAction::Cancel,     "negativo = Cancelar");
}

// ============================================================================
// Teste 11: Snapshot/restore de mix/on EXCLUINDO o canal RTA da reativação.
// ============================================================================
static void testMixSnapshotRestore()
{
    std::array<bool, kNumChannels> mixOn;
    mixOn.fill (true);   // todos os canais ativos antes da preparação

    const int rtaCh = 16;
    auto snap = autoEqCaptureMixOn (mixOn, rtaCh);

    // Durante a medição, tudo foi mutado.
    std::array<bool, kNumChannels> muted;
    muted.fill (false);

    auto restored = autoEqRestoreMixOnExcludingRta (snap);

    // Todos os canais físicos voltam, EXCETO o canal RTA (permanece mutado).
    for (int ch = 0; ch < kNumChannels; ++ch)
    {
        if (ch == rtaCh)
            check (! restored[(size_t) ch], "canal RTA NÃO reativado no restore");
        else
            check (restored[(size_t) ch], "canal físico reativado no restore");
    }

    // O snapshot preserva o estado capturado.
    check (snap.mixOn[(size_t) rtaCh], "snapshot captura estado original do RTA");
    check (snap.rtaChannel == rtaCh, "snapshot guarda o canal RTA");

    // Canal RTA inválido: restore não quebra (não exclui ninguém).
    AutoEqMixSnapshot badSnap;
    badSnap.mixOn.fill (true);
    badSnap.rtaChannel = -1;
    auto badRestored = autoEqRestoreMixOnExcludingRta (badSnap);
    bool allOn = true;
    for (int ch = 0; ch < kNumChannels; ++ch)
        if (! badRestored[(size_t) ch])
            allOn = false;
    check (allOn, "RTA inválido não exclui canais");
}

// ============================================================================
static int runTests()
{
    testMenuOrder();
    testModeAndBands();
    testOutputsAndGroups();
    testRtaChannel();
    testQueue();
    testSnapshotRestore();
    testPinkNoise();
    testPinkNoiseStopFadeOut();
    testPinkNoisePanicMute();
    testCloseButtonSilencesPinkNoise();
    testEngine();
    testModeStoreSync();
    testManualFallback();
    testMixSnapshotRestore();

    std::cout << (failures == 0 ? "AutoEqTests OK" : "AutoEqTests FALHOU")
              << " (" << failures << " falhas)" << std::endl;
    return failures == 0 ? 0 : 1;
}

int main()
{
    return runTests();
}
