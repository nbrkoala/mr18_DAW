// Testes do AutoEQ (31 bandas / multi-saída): ordem/registro do menu, sincronia
// PEQ/GEQ/TEQ, fallback manual, fila multi-saída, Auto-Gain/clip e snapshot/
// restore mantendo canal RTA mutado. Camadas puras (sem GUI/OSC/socket).
#include "AutoEqModel.h"
#include "PinkNoise.h"
#include "AutoEqEngine.h"
#include "AutoEqLifecycle.h"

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

    // Correção limitada: cortes até -15 dB, reforços até +3 dB.
    bool withinLimit = true;
    for (int b = 0; b < 31; ++b)
        if (m.correctionDb[(size_t) b] < -15.0f || m.correctionDb[(size_t) b] > 3.0f)
            withinLimit = false;
    check (withinLimit, "correção limitada a [-15, +3] dB");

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
// Teste 12: ciclo de vida real (AutoEqLifecycle é o mesmo caminho usado por
// AutoEqWindow): Etapa 2 (ruído ligado) → Etapa 4 → Parar ruído (kill-switch)
// → closeButtonPressed()/close() deixa estado limpo, janela fechada e canal
// RTA fora da reativação de mix/on.
// ============================================================================
static void testLifecycleStage2ToStage4StopAndClose()
{
    AutoEqLifecycle lc;
    int attachCalls = 0, detachCalls = 0, restoreCalls = 0;
    PinkNoiseGenerator* attachedNoise = nullptr;

    lc.onAttach = [&] (PinkNoiseGenerator& n) { ++attachCalls; attachedNoise = &n; };
    lc.onDetach = [&] { ++detachCalls; attachedNoise = nullptr; };
    lc.onRestore = [&] { ++restoreCalls; };

    // Snapshot do mix/on: tudo ligado antes de preparar; canal RTA = 16.
    std::array<bool, kNumChannels> mixOn;
    mixOn.fill (true);
    lc.setMixSnapshot (autoEqCaptureMixOn (mixOn, 16));

    lc.open();
    check (lc.isWindowOpen(), "lifecycle: open() deixa a janela aberta");
    check (! lc.isNoiseActive(), "lifecycle: abre com ruído inativo");
    check (! lc.isShutdownDone(), "lifecycle: open() limpa shutdown");
    check (lc.stage() == AutoEqLifecycleStage::Stage1, "lifecycle: abre na Etapa 1");

    // Etapa 2: liga o ruído rosa (fade-in zero no teste) e anexa ao Player.
    lc.advanceTo (AutoEqLifecycleStage::Stage2);
    lc.startNoise (0.25f, 0.0);
    check (lc.isNoiseActive(), "Etapa 2: ruído ativo após start");
    check (lc.isNoiseAttached(), "Etapa 2: ruído anexado ao Player");
    check (attachCalls == 1, "Etapa 2: callback de attach chamado 1 vez");
    check (attachedNoise == &lc.noise(), "Etapa 2: Player recebe o gerador do lifecycle");

    float peak = 0.0f;
    for (int i = 0; i < 512; ++i)
        peak = std::max (peak, std::abs (lc.noise().nextSample()));
    check (peak > 0.0f, "Etapa 2: gerador produz sinal não nulo");

    // Etapa 4: botão "Parar ruído" (kill-switch imediato, sem fade).
    lc.advanceTo (AutoEqLifecycleStage::Stage4);
    check (lc.stage() == AutoEqLifecycleStage::Stage4, "Etapa 4 alcançada");
    lc.stopNoise();   // mesmo caminho de AutoEqWindow::stopPinkNoise()
    check (! lc.isNoiseActive(), "Parar ruído: isNoiseActive() == false");
    check (! lc.noise().isActive(), "Parar ruído: gerador inativo");
    check (! lc.noise().isEnabled() && ! lc.noise().isFading(), "Parar ruído: sem fade pendente");
    check (lc.noise().currentGain() == 0.0f, "Parar ruído: ganho zerado imediatamente");
    check (lc.noise().level() == 0.0f, "Parar ruído: nível zerado");
    check (lc.noise().nextSample() == 0.0f, "Parar ruído: silêncio no mesmo bloco");
    check (detachCalls == 1, "Parar ruído: desanexa o Player");

    // Não religa sozinho (Timer/Auto-Gain não podem reativar), mesmo com nível alto.
    lc.noise().setLevel (0.9f);
    bool stayedZero = true;
    for (int i = 0; i < 20000; ++i)
        if (lc.noise().nextSample() != 0.0f)
            stayedZero = false;
    check (stayedZero, "Parar ruído: não reativa sozinho depois");
    check (lc.noise().currentGain() == 0.0f, "Parar ruído: ganho permanece 0");

    // Re-liga e fecha pela janela (closeButtonPressed → close()).
    lc.startNoise (0.25f, 0.0);
    check (lc.isNoiseActive() && lc.isNoiseAttached(), "re-ligou o ruído antes de fechar");
    check (attachCalls == 2 && detachCalls == 1, "re-attach contabilizado");

    const bool closedNow = lc.close();
    check (closedNow, "close() executa o shutdown agora");
    check (! lc.isNoiseActive(), "fechou: isNoiseActive() == false");
    check (lc.isClosedOrDestroyed(), "fechou: janela fechada/destruída");
    check (! lc.isNoiseAttached(), "fechou: Player desanexado");
    check (lc.isShutdownDone(), "fechou: shutdown marcado como concluído");
    check (detachCalls == 2, "fechou: detach do Player no close");
    check (restoreCalls == 1, "fechou: restore seguro chamado exatamente 1 vez");
    check (lc.noise().nextSample() == 0.0f, "fechou: ruído em silêncio");
    check (! lc.noise().isActive() && lc.noise().currentGain() == 0.0f, "fechou: gerador zerado");

    // Restore seguro: canais físicos voltam, EXCETO o canal RTA (16).
    const auto restored = lc.restoredMixOn();
    bool rtaStaysMuted = ! restored[(size_t) 16];
    bool physicalOn = true;
    for (int ch = 0; ch < kNumChannels; ++ch)
        if (ch != 16 && ! restored[(size_t) ch])
            physicalOn = false;
    check (rtaStaysMuted, "fechou: canal RTA excluído da reativação de mix/on");
    check (physicalOn, "fechou: canais físicos reativados no restore");

    // Idempotência: close() repetido (destrutor/closeInstance) não restaura de novo.
    check (! lc.close(), "close() repetido não executa de novo");
    check (restoreCalls == 1, "restore não repete no close idempotente");
    check (lc.isClosedOrDestroyed() && ! lc.isNoiseActive(), "estado segue limpo após close repetido");

    // Reabrir deixa estado novo e limpo.
    lc.open();
    check (lc.isWindowOpen() && ! lc.isShutdownDone() && ! lc.isNoiseActive(),
           "reabrir: janela aberta, sem shutdown pendente e ruído desligado");
}

// ============================================================================
// Teste 13: análise espectral 1/3 de oitava com sinal real (enviado x captado)
// via pocketfft + clamp de reforço em +3 dB (corte até -15 dB).
// ============================================================================
static void testThirdOctaveBandsAndClamp()
{
    // Senoide de 1 kHz, amplitude 0.5 → 10log10(0.5²/2) ≈ -9.03 dBFS.
    constexpr int N = 4096;
    std::vector<float> sine ((size_t) N);

    for (int i = 0; i < N; ++i)
        sine[(size_t) i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0
                                                    * (double) i / 48000.0);

    const auto bands = AutoEqEngine::computeThirdOctaveBands (sine.data(), N, 48000.0);

    int maxBand = 0;
    for (int b = 1; b < 31; ++b)
        if (bands[(size_t) b] > bands[(size_t) maxBand])
            maxBand = b;

    // kGeqFreqs[17] = 1000 Hz.
    check (maxBand == 17, "1 kHz cai na banda 17 (1 kHz)");
    check (bands[(size_t) 17] > -12.0f && bands[(size_t) 17] < -6.0f,
           "senoide 1 kHz A=0.5 → ~-9 dBFS na banda 1 kHz");
    check (bands[(size_t) 0] < -60.0f, "banda distante (20 Hz) fica no piso para senoide 1 kHz");
    check (bands[(size_t) 30] < -60.0f, "banda distante (20 kHz) fica no piso para senoide 1 kHz");

    // Ruído rosa real: várias bandas com energia não nula (não é tudo piso).
    PinkNoiseGenerator pink;
    pink.setLevel (0.5f);
    pink.setEnabled (true, 0.0);
    std::vector<float> pinkSamples ((size_t) N);

    for (int i = 0; i < N; ++i)
        pinkSamples[(size_t) i] = pink.nextSample();

    const auto pinkBands = AutoEqEngine::computeThirdOctaveBands (pinkSamples.data(), N, 48000.0);

    int liveBands = 0;
    float pinkMax = -200.0f;
    for (int b = 0; b < 31; ++b)
    {
        if (pinkBands[(size_t) b] > -90.0f)
            ++liveBands;
        pinkMax = std::max (pinkMax, pinkBands[(size_t) b]);
    }

    check (liveBands >= 10, "ruído rosa real acende várias bandas 1/3 de oitava");
    check (pinkMax > -60.0f, "ruído rosa real tem nível não nulo nas bandas");

    // Silêncio absoluto: todas as bandas no piso.
    std::vector<float> silence ((size_t) N, 0.0f);
    const auto silentBands = AutoEqEngine::computeThirdOctaveBands (silence.data(), N, 48000.0);
    bool allFloor = true;
    for (int b = 0; b < 31; ++b)
        if (silentBands[(size_t) b] > kAutoEqFloorDb + 0.01f)
            allFloor = false;
    check (allFloor, "silêncio → todas as bandas no piso");

    // Clamp de correção: referência plana; captado com dip profundo em uma
    // banda e pico grande em outra (média zero) → +3 dB máx e -15 dB mín.
    std::array<float, 31> sentFlat {};
    std::array<float, 31> captured {};
    sentFlat.fill (-20.0f);
    captured.fill (-20.0f);
    captured[0] = -60.0f;    // dip profundo → pede reforço > +3 dB
    captured[30] = 20.0f;    // pico grande → pede corte > 15 dB

    const auto corr = autoEqComputeCorrection (sentFlat, captured);
    check (corr.hasSent && corr.hasCaptured, "curva: enviado e captado detectados");
    check (near (corr.correctionDb[0], +3.0, 0.01), "reforço saturado no clamp de +3 dB");
    check (near (corr.correctionDb[30], -15.0, 0.01), "corte saturado no clamp de -15 dB");

    bool within = true;
    for (int b = 0; b < 31; ++b)
    {
        if (corr.correctionDb[(size_t) b] > 3.0f + 0.001f
            || corr.correctionDb[(size_t) b] < -15.0f - 0.001f)
            within = false;

        // Depois = Antes + correção (limite de segurança ±60 dB).
        const float expectedAfter = juce::jlimit (-60.0f, 60.0f,
                                                  corr.beforeErrorDb[(size_t) b] + corr.correctionDb[(size_t) b]);
        if (! near (corr.afterErrorDb[(size_t) b], expectedAfter, 0.01))
            within = false;

        if (corr.afterDb[(size_t) b] < kAutoEqFloorDb - 0.01f)
            within = false;
    }
    check (within, "todas as bandas dentro de [-15, +3] e Depois = Antes + correção");

    // Banda sem nenhum sinal captado (piso) pede reforço máximo (+3 dB).
    std::array<float, 31> capturedFloor {};
    for (int b = 0; b < 31; ++b)
        capturedFloor[(size_t) b] = (b == 17) ? -20.0f : kAutoEqFloorDb;
    const auto corrFloor = autoEqComputeCorrection (sentFlat, capturedFloor);
    bool boostClamped = true;
    for (int b = 0; b < 31; ++b)
        if (b != 17 && ! near (corrFloor.correctionDb[(size_t) b], +3.0, 0.01))
            boostClamped = false;
    check (boostClamped, "bandas no piso (sem captação) saturam em +3 dB, nunca mais");

    // Engine ao vivo: bloco de referência (enviado) + bloco captado reais.
    AutoEqModel model;
    PinkNoiseGenerator noise;
    AutoEqEngine engine (model, noise);
    engine.analyzeBlock (sine.data(), N, 48000.0);
    engine.analyzeReferenceBlock (pinkSamples.data(), N, 48000.0);
    check (engine.hasLiveCaptured() && engine.hasLiveSent(), "engine: blocos ao vivo preenchidos");
    check (engine.updateLiveSpectrum(), "engine: updateLiveSpectrum() analisou os blocos");
    check (engine.liveSentDb()[(size_t) 10] > -90.0f, "engine: curva enviado (rosa) não nula");
    check (engine.liveCapturedDb()[(size_t) 17] > -30.0f, "engine: curva captado (1 kHz) não nula");

    auto m = engine.measureOutput (0, 0.001);
    check (m.ok && m.hasSent && m.hasCaptured, "measureOutput: medição com enviado e captado reais");
    check (m.sentDb[(size_t) 10] > -90.0f, "measureOutput: sentDb preenchido (ruído rosa enviado)");
    check (m.capturedDb[(size_t) 17] > -30.0f, "measureOutput: capturedDb preenchido (microfone)");
    check (m.targetDb[(size_t) 10] == m.sentDb[(size_t) 10], "measureOutput: alvo = referência enviada");
    bool boostOk = true;
    for (int b = 0; b < 31; ++b)
        if (m.correctionDb[(size_t) b] > 3.0f + 0.001f || m.correctionDb[(size_t) b] < -15.0f - 0.001f)
            boostOk = false;
    check (boostOk, "measureOutput: correção respeita clamp [-15, +3] dB");
}

// ============================================================================
// Teste 14: rótulos das 31 bandas — formatação e layout sem colisão.
// ============================================================================
static void testBandLabelsNoCollision()
{
    // 31 rótulos não vazios e únicos (sem repetição).
    std::vector<juce::String> labels;
    bool allNonEmpty = true;

    for (int b = 0; b < 31; ++b)
    {
        const auto l = autoEqFormatBandLabel (b);
        if (l.isEmpty())
            allNonEmpty = false;
        labels.push_back (l);
    }
    check (allNonEmpty, "31 rótulos de banda não vazios");
    check (autoEqFormatBandLabel (-1).isEmpty() && autoEqFormatBandLabel (31).isEmpty(),
           "rótulo fora de 0..30 é vazio");

    bool unique = true;
    for (int i = 0; i < 31; ++i)
        for (int j = i + 1; j < 31; ++j)
            if (labels[(size_t) i] == labels[(size_t) j])
                unique = false;
    check (unique, "31 rótulos de banda únicos");

    // Largura mínima da janela (760) menos margens (40) = 720 px; e largura máxima.
    for (int areaW : { 720, 1000, 1360 })
    {
        const int areaX = 20;
        const auto rects = autoEqLayoutBandLabels (areaX, 300, areaW, 14, 2);
        check ((int) rects.size() == 31, "layout produz 31 rótulos");

        bool inside = true, fits = true, noOverlap = true;

        for (const auto& r : rects)
        {
            if (r.x < areaX || r.x + r.w > areaX + areaW || r.y < 300)
                inside = false;
            if (r.w < autoEqLabelEstimatedWidth (r.text))
                fits = false;
        }

        // Mesma fileira: ordenado por banda, vizinhos não se sobrepõem.
        for (int row = 0; row < 2; ++row)
        {
            int prevRight = -1e9;
            for (const auto& r : rects)
            {
                if (r.row != row)
                    continue;
                if (r.x < prevRight)
                    noOverlap = false;
                prevRight = r.x + r.w;
            }
        }

        // Fileiras distintas não compartilham a mesma faixa vertical.
        const int topRowBottom = rects[0].y + rects[0].h;
        check (topRowBottom <= rects[1].y, "fileiras de rótulos não se sobrepõem verticalmente");
        check (inside, "rótulos dentro da área da janela");
        check (fits, "largura do rótulo comporta o texto estimado");
        check (noOverlap, "rótulos da mesma fileira sem colisão de largura");
    }
}

// ============================================================================
// Teste 15: +48V é SOMENTE manual (botão 48V). Único endereço OSC auditado:
// /headamp/NN/phantom (pPhantom em XAirParams.h) para canal físico 1..16;
// Aux estéreo/inválido não envia e pede ativação manual; restore nunca
// reenvia pPhantom; prepareAutoEq não contém chamada automática de +48V.
// ============================================================================
static juce::String readRepoSource (const juce::String& relPath)
{
    for (const char* prefix : { "", "../", "../../" })
    {
        const auto f = juce::File::getCurrentWorkingDirectory()
                           .getChildFile (juce::String (prefix) + relPath);
        if (f.existsAsFile())
            return f.loadFileAsString();
    }

    return {};
}

static void testPhantomManualOnly()
{
    // Endereço auditado em XAirParams.h / usado por MR18Osc::sendParam.
    check (paramDef (pPhantom).headamp, "pPhantom é parâmetro /headamp/NN/...");
    check (juce::String (paramDef (pPhantom).tail) == "phantom", "pPhantom tail = phantom");
    check (paramDef (pPhantom).conv == Conv::Int, "pPhantom é Int 0/1");
    check (paramAddress (0, pPhantom) == "/headamp/01/phantom", "endereço auditado canal 01");
    check (paramAddress (15, pPhantom) == "/headamp/16/phantom", "endereço auditado canal 16");

    // Canal físico com pré: clique manual liga → envia OSC + aviso de confirmação manual.
    const auto on1 = autoEqPlanPhantom (0, true);
    check (on1.sendOsc, "canal físico: clique ligar envia OSC");
    check (! on1.unsupported, "canal físico: suportado");
    check (on1.channel == 0 && near (on1.value, 1.0), "canal físico: canal 0 / valor 1");
    check (on1.address == "/headamp/01/phantom", "canal físico 1: /headamp/01/phantom");
    check (on1.warning && on1.message.isNotEmpty(), "canal físico: aviso presente");
    check (on1.message.containsIgnoreCase ("manual"), "aviso pede conferência/atuação manual");

    const auto off16 = autoEqPlanPhantom (15, false);
    check (off16.sendOsc && off16.address == "/headamp/16/phantom",
           "canal físico 16: endereço auditado");
    check (near (off16.value, 0.0), "clique desligar envia valor 0");

    // Aux estéreo (índice 16) e inválidos: NENHUM OSC; aviso claro de ativação manual.
    for (int ch : { 16, 17, -1 })
    {
        const auto plan = autoEqPlanPhantom (ch, true);
        check (! plan.sendOsc, "canal sem pré: NÃO envia OSC");
        check (plan.unsupported, "canal sem pré: marcado como não suportado");
        check (plan.address.isEmpty(), "canal sem pré: endereço vazio");
        check (plan.warning && plan.message.isNotEmpty(), "canal sem pré: aviso presente");
        check (plan.message.containsIgnoreCase ("manual"), "canal sem pré: aviso pede ativação manual");
    }

    check (! autoEqRtaChannelHasPreamp (16), "Aux estéreo sem pré-amplificador");
    check (autoEqRtaChannelHasPreamp (15), "canal físico 16 tem pré-amplificador");
    check (! autoEqRtaChannelHasPreamp (-1), "canal inválido sem pré-amplificador");

    // +48V nunca entra no restore automático.
    check (! autoEqRestoreSendsParam ((int) pPhantom), "restore NÃO reenvia pPhantom");
    check (autoEqRestoreSendsParam ((int) pEqOn), "restore reenvia eq/on");
    check (autoEqRestoreSendsParam ((int) pLcOn), "restore reenvia preamp/hpon");
    check (autoEqRestoreSendsParam ((int) pGain), "restore reenvia gain");
    check (! autoEqRestoreSendsParam (-1) && ! autoEqRestoreSendsParam (kNumParams),
           "restore ignora id inválido");

    // Regressão textual no Main.cpp: prepareAutoEq não toca em +48V; restore
    // usa o filtro (nunca sendParam de pPhantom); único envio de pPhantom é o
    // callback manual onSetPhantom.
    const auto mainSrc = readRepoSource ("Source/Main.cpp");
    check (mainSrc.isNotEmpty(), "Source/Main.cpp acessível para a regressão de +48V");

    const int prepPos = mainSrc.indexOf ("void prepareAutoEq()");
    const int restorePos = mainSrc.indexOf ("void restoreAutoEqSnapshot()");
    const int afterRestorePos = mainSrc.indexOf ("// Atualização pelo próprio app");

    check (prepPos >= 0 && restorePos > prepPos, "prepare/restore encontrados no Main.cpp");

    if (prepPos >= 0 && restorePos > prepPos)
    {
        const auto prepBody = mainSrc.substring (prepPos, restorePos);
        check (! prepBody.contains ("pPhantom") && ! prepBody.contains ("phantom"),
               "prepareAutoEq NÃO aciona +48V automaticamente");

        if (afterRestorePos > restorePos)
        {
            const auto restoreBody = mainSrc.substring (restorePos, afterRestorePos);
            check (! restoreBody.contains ("sendParam (rta, pPhantom"),
                   "restoreAutoEqSnapshot NÃO reenvia pPhantom");
            check (restoreBody.contains ("autoEqRestoreSendsParam"),
                   "restoreAutoEqSnapshot usa o filtro de parâmetros (sem pPhantom)");
        }
    }

    const int manualPos = mainSrc.indexOf ("win->onSetPhantom");
    check (manualPos >= 0, "callback manual onSetPhantom existe");
    check (mainSrc.indexOf ("osc.sendParam (ch, pPhantom") > manualPos,
           "único envio de pPhantom é no callback manual onSetPhantom");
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
    testLifecycleStage2ToStage4StopAndClose();
    testThirdOctaveBandsAndClamp();
    testBandLabelsNoCollision();
    testPhantomManualOnly();

    std::cout << (failures == 0 ? "AutoEqTests OK" : "AutoEqTests FALHOU")
              << " (" << failures << " falhas)" << std::endl;
    return failures == 0 ? 0 : 1;
}

int main()
{
    return runTests();
}
