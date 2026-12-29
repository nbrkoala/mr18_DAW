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

    // Input (microfone) padrão OFF: leitura/medição de microfone bloqueadas
    // até a escolha explícita de um canal (abertura/reset/reentrada).
    check (model.rtaChannel() == -1, "Input padrão = Off (-1)");

    model.setRtaChannel (8);
    check (model.rtaChannel() == 8, "canal RTA = 8 (escolha explícita)");

    model.setRtaChannel (-5);
    check (model.rtaChannel() == -1, "canal RTA clampeado a Off (-1)");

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

    // Correção limitada à faixa NATIVA COMPLETA: cortes até -15 dB, reforços
    // até +15 dB (sem trava artificial em +3).
    bool withinLimit = true;
    for (int b = 0; b < 31; ++b)
        if (m.correctionDb[(size_t) b] < -15.0f || m.correctionDb[(size_t) b] > 15.0f)
            withinLimit = false;
    check (withinLimit, "correção limitada à faixa nativa [-15, +15] dB");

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
// via pocketfft + clamp da faixa nativa -15/+15 dB (reforço até +15, corte até
// -15; sem trava artificial em +3).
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
    // banda e pico grande em outra (média zero) → +15 dB máx e -15 dB mín
    // (faixa nativa completa do GEQ da mesa).
    std::array<float, 31> sentFlat {};
    std::array<float, 31> captured {};
    sentFlat.fill (-20.0f);
    captured.fill (-20.0f);
    captured[0] = -60.0f;    // dip profundo → pede reforço > +15 dB
    captured[30] = 20.0f;    // pico grande → pede corte > 15 dB

    const auto corr = autoEqComputeCorrection (sentFlat, captured);
    check (corr.hasSent && corr.hasCaptured, "curva: enviado e captado detectados");
    check (near (corr.correctionDb[0], +15.0, 0.01), "reforço saturado no clamp nativo de +15 dB");
    check (near (corr.correctionDb[30], -15.0, 0.01), "corte saturado no clamp de -15 dB");

    bool within = true;
    for (int b = 0; b < 31; ++b)
    {
        if (corr.correctionDb[(size_t) b] > 15.0f + 0.001f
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
    check (within, "todas as bandas dentro de [-15, +15] e Depois = Antes + correção");

    // Banda sem nenhum sinal captado (piso) pede reforço máximo (+15 dB nativo).
    std::array<float, 31> capturedFloor {};
    for (int b = 0; b < 31; ++b)
        capturedFloor[(size_t) b] = (b == 17) ? -20.0f : kAutoEqFloorDb;
    const auto corrFloor = autoEqComputeCorrection (sentFlat, capturedFloor);
    bool boostClamped = true;
    for (int b = 0; b < 31; ++b)
        if (b != 17 && ! near (corrFloor.correctionDb[(size_t) b], +15.0, 0.01))
            boostClamped = false;
    check (boostClamped, "bandas no piso (sem captação) saturam em +15 dB (teto nativo)");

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
        if (m.correctionDb[(size_t) b] > 15.0f + 0.001f || m.correctionDb[(size_t) b] < -15.0f - 0.001f)
            boostOk = false;
    check (boostOk, "measureOutput: correção respeita a faixa nativa [-15, +15] dB");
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

static juce::String sourceFromTo (const juce::String& src,
                                  const juce::String& startMarker,
                                  const juce::String& endMarker)
{
    const int a = src.indexOf (startMarker);

    if (a < 0)
        return {};

    const auto rest = src.substring (a);
    const int b = rest.indexOf (endMarker);

    if (b < 0)
        return rest;

    return rest.substring (0, b);
}

static int countOccurrences (const juce::String& haystack, const juce::String& needle)
{
    if (needle.isEmpty())
        return 0;

    int count = 0;
    int pos = 0;

    while (pos < haystack.length())
    {
        const int found = haystack.substring (pos).indexOf (needle);

        if (found < 0)
            break;

        ++count;
        pos += found + needle.length();
    }

    return count;
}

// ============================================================================
// Teste 16: rótulos da Etapa 1 — "Tipo:" (Full Range padrão na abertura e no
// reset) e "Input (microfone)" (antes "Papel do grupo:" / "Canal RTA").
// ============================================================================
static void testStage1LabelsAndFullRangeDefault()
{
    check (autoEqTypeLabel() == juce::String::fromUTF8 ("Tipo:"), "Etapa 1: rótulo 'Tipo:'");
    check (autoEqInputLabel() == juce::String::fromUTF8 ("Input (microfone)"),
           "Etapa 1: rótulo 'Input (microfone)'");

    // Combo Tipo: 5 itens (Sub..Full Range); índice 4 = Full Range (5º item).
    check (autoEqTypeComboIndex (AutoEqOutput::Group::FullRange) == 4,
           "Tipo: Full Range = índice 4 (5º item)");
    check (autoEqGroupForTypeComboIndex (4) == AutoEqOutput::Group::FullRange,
           "Tipo: índice 4 → Full Range");
    check (autoEqTypeComboIndex (AutoEqOutput::Group::Sub) == 0, "Tipo: Sub = índice 0");
    check (autoEqGroupForTypeComboIndex (99) == AutoEqOutput::Group::FullRange,
           "Tipo: índice inválido satura em Full Range");

    // Abertura: todas as saídas em Full Range, HPF/LPF desligados.
    AutoEqModel model;
    bool allFull = true;

    for (int i = 0; i < model.numOutputs(); ++i)
        if (model.output (i).group != AutoEqOutput::Group::FullRange || model.output (i).hpfOn
            || model.output (i).lpfOn)
            allFull = false;

    check (allFull, "abertura: todas as saídas em Full Range por padrão");

    // Reset: volta a Full Range, HPF/LPF off e 31 bandas zeradas; mantém canal
    // de medição e modo.
    model.setRtaChannel (7);
    model.setMode (AutoEqMode::TEQ);
    model.setGeqGain (3, 5.0);
    model.outputRef (1).group = AutoEqOutput::Group::Sub;
    model.outputRef (1).hpfOn = true;
    model.outputRef (1).lpfOn = true;

    model.reset();

    bool resetOk = true;

    for (int i = 0; i < model.numOutputs(); ++i)
    {
        const auto& o = model.output (i);

        if (o.group != AutoEqOutput::Group::FullRange || o.hpfOn || o.lpfOn)
            resetOk = false;

        for (int b = 0; b < 31; ++b)
            if (! near (o.geqGains[(size_t) b], 0.0))
                resetOk = false;
    }

    check (resetOk, "reset: todas as saídas em Full Range, HPF/LPF off, 31 bandas zeradas");
    check (model.rtaChannel() == -1, "reset coloca o Input (microfone) em Off");
    check (model.mode() == AutoEqMode::TEQ, "reset mantém o modo PEQ|GEQ|TEQ");

    // Regressão textual: a janela usa os novos rótulos/helpers e não os antigos.
    const auto src = readRepoSource ("Source/AutoEqWindow.cpp");
    check (src.isNotEmpty(), "AutoEqWindow.cpp acessível para a regressão da Etapa 1");
    check (! src.contains ("Papel do grupo"), "janela não usa mais 'Papel do grupo:'");
    check (! src.contains (juce::String::fromUTF8 ("Canal RTA (medi")),
           "janela não usa mais 'Canal RTA (medição)'");
    check (src.contains ("groupLabel->setText (autoEqTypeLabel()"), "janela usa autoEqTypeLabel() em Tipo:");
    check (src.contains ("rtaLabel->setText (autoEqInputLabel()"), "janela usa autoEqInputLabel() em Input (microfone)");
    check (src.contains ("autoEqTypeComboIndex (out.group)"),
           "combo Tipo usa o índice consistente (Full Range padrão)");
    check (src.contains ("autoEqGroupForTypeComboIndex (groupBox->getSelectedItemIndex())"),
           "onChange do Tipo mapeia índice 0..4 → Group");

    const auto reopenBody = sourceFromTo (src, "void AutoEqWindow::reopen()",
                                          "void AutoEqWindow::cancelAutoGain()");
    check (reopenBody.contains ("model_.reset()"), "reopen() reseta o modelo (Full Range padrão)");

    const auto resetBody = sourceFromTo (src, "void AutoEqWindow::onReset()",
                                         "void AutoEqWindow::onReMeasure()");
    check (resetBody.contains ("model_.reset()"), "Zerar/reset restaura Full Range");
}

// ============================================================================
// Teste 17: panicStopPinkNoise() zera o áudio imediatamente mesmo após start
// (inclusive com fade-in), desanexa o Player e é repetível; closeButtonPressed
// não bloqueia e sempre executa o kill-switch + shutdown seguro.
// ============================================================================
static void testPanicStopPinkNoiseAfterStart()
{
    AutoEqLifecycle lc;
    int detachCalls = 0;
    lc.onDetach = [&] { ++detachCalls; };

    lc.open();
    lc.startNoise (0.8f, 0.0);
    check (lc.isNoiseActive() && lc.isNoiseAttached(), "start: ruído ativo e anexado");

    float peak = 0.0f;
    for (int i = 0; i < 256; ++i)
        peak = std::max (peak, std::abs (lc.noise().nextSample()));
    check (peak > 0.0f, "start: gerador produz sinal");

    lc.panicStopPinkNoise();
    check (! lc.isNoiseActive(), "panicStopPinkNoise: ruído inativo");
    check (! lc.isNoiseAttached(), "panicStopPinkNoise: desanexado do Player");
    check (! lc.noise().isActive() && ! lc.noise().isEnabled() && ! lc.noise().isFading(),
           "panicStopPinkNoise: gerador parado sem fade");
    check (lc.noise().currentGain() == 0.0f && lc.noise().level() == 0.0f,
           "panicStopPinkNoise: ganho e nível zerados");
    check (lc.noise().nextSample() == 0.0f, "panicStopPinkNoise: silêncio na primeira amostra");
    check (detachCalls == 1, "panicStopPinkNoise: detach imediato");

    lc.noise().setLevel (1.0f);
    bool allZero = true;
    for (int i = 0; i < 4096; ++i)
        if (lc.noise().nextSample() != 0.0f)
            allZero = false;
    check (allZero, "panicStopPinkNoise: continua em silêncio depois");

    // Repetível: religa (mesmo com fade-in) e para de novo na primeira amostra.
    lc.startNoise (0.5f, 0.1);
    for (int i = 0; i < 32; ++i)
        lc.noise().nextSample();
    check (lc.isNoiseActive() && lc.isNoiseAttached(), "religou após panicStop (fade-in)");
    lc.panicStopPinkNoise();
    check (! lc.isNoiseActive() && ! lc.isNoiseAttached(), "segundo panicStop: inativo e desanexado");
    check (lc.noise().nextSample() == 0.0f && lc.noise().currentGain() == 0.0f,
           "segundo panicStop: silêncio imediato no meio do fade-in");
    check (detachCalls == 2, "segundo panicStop: detach imediato");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    check (winSrc.isNotEmpty(), "AutoEqWindow.cpp acessível para a regressão de fechamento");

    const auto panicBody = sourceFromTo (winSrc, "void AutoEqWindow::panicStopPinkNoise()",
                                         "void AutoEqWindow::stopPinkNoise()");
    check (panicBody.contains ("lifecycle_.panicStopPinkNoise()"),
           "panicStopPinkNoise da janela chama o kill-switch do lifecycle");
    check (panicBody.indexOf ("lifecycle_.panicStopPinkNoise()") < panicBody.indexOf ("cancelAutoGain()"),
           "panicStop silencia o ruído antes de aguardar o Auto-Gain");

    const auto safeBody = sourceFromTo (winSrc, "void AutoEqWindow::safeShutdown()",
                                        "void AutoEqWindow::resized()");
    check (safeBody.contains ("stopTimer()"), "safeShutdown para todos os Timers");
    check (safeBody.contains ("lifecycle_.panicStopPinkNoise()"),
           "safeShutdown executa panicStop incondicional");
    check (safeBody.contains ("cancelAutoGain()"), "safeShutdown cancela o Auto-Gain");
    check (safeBody.contains ("lifecycle_.close()"), "safeShutdown faz close (detach + restore)");
    check (safeBody.indexOf ("lifecycle_.panicStopPinkNoise()") < safeBody.indexOf ("cancelAutoGain()"),
           "safeShutdown silencia antes do join do Auto-Gain");

    const auto closeBody = sourceFromTo (winSrc, "void AutoEqWindow::closeButtonPressed()",
                                         "void AutoEqWindow::requestShutdown()");
    check (closeBody.contains ("safeShutdown()"), "closeButtonPressed chama safeShutdown()");
    check (closeBody.contains ("setVisible (false)"), "closeButtonPressed esconde a janela");
    check (closeBody.contains ("instance_ = nullptr"), "closeButtonPressed libera o singleton");
    check (closeBody.contains ("MessageManager::callAsync"), "closeButtonPressed destrói via callAsync");
    check (closeBody.contains ("delete dying"), "closeButtonPressed agenda delete");
    check (! closeBody.contains ("Thread::sleep"), "closeButtonPressed não bloqueia a UI");
}

// ============================================================================
// Teste 18: confirmação OK na tela de resultado para o ruído rosa na MESMA
// ação (sem fade) e mantém "Refazer medição" e "Voltar" disponíveis.
// ============================================================================
static void testMeasurementOkStopsNoiseAndKeepsReMeasure()
{
    const auto labels = autoEqResultActionLabels();
    check (labels.size() == 3, "tela de conclusão: 3 ações");
    check (labels.contains (autoEqResultOkLabel())
               && autoEqResultOkLabel() == juce::String::fromUTF8 ("OK"),
           "tela de conclusão: OK");
    check (labels.contains (autoEqResultReMeasureLabel())
               && autoEqResultReMeasureLabel() == juce::String::fromUTF8 ("Refazer medição"),
           "tela de conclusão: Refazer medição");
    check (labels.contains (autoEqBackButtonLabel()), "tela de conclusão: Voltar");

    AutoEqLifecycle lc;
    int detachCalls = 0;
    lc.onDetach = [&] { ++detachCalls; };
    lc.open();
    lc.startNoise (0.5f, 0.0);
    for (int i = 0; i < 64; ++i)
        lc.noise().nextSample();
    check (lc.isNoiseActive(), "antes do OK: ruído rosa ativo");

    const bool silent = lc.confirmMeasurementOk();
    check (silent, "OK: confirma parada automática do ruído");
    check (! lc.isNoiseActive() && ! lc.isNoiseAttached(),
           "OK: ruído parado e desanexado na mesma ação");
    check (lc.noise().nextSample() == 0.0f && lc.noise().currentGain() == 0.0f,
           "OK: silêncio imediato (sem fade)");
    check (detachCalls == 1, "OK: detach imediato");

    // Refazer medição continua possível (religa o ruído) depois da parada.
    lc.startNoise (0.5f, 0.0);
    check (lc.isNoiseActive(), "Refazer medição: ruído pode ser religado");
    lc.panicStopPinkNoise();

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    const auto resultBody = sourceFromTo (winSrc, "void AutoEqWindow::showStage3Result()",
                                          "void AutoEqWindow::showStage4()");
    check (resultBody.contains ("autoEqResultReMeasureLabel()"), "resultado tem botão Refazer medição");
    check (resultBody.contains ("autoEqResultOkLabel()"), "resultado tem botão OK");
    check (resultBody.contains ("addBackButton"), "resultado tem botão Voltar");
    check (resultBody.contains ("reMeasureBtn->onClick = [this] { showStage3(); }"),
           "Refazer medição volta à medição da mesma saída");

    const auto confirmBody = sourceFromTo (winSrc, "void AutoEqWindow::confirmMeasurementResult()",
                                           "void AutoEqWindow::onReset()");
    check (confirmBody.contains ("lifecycle_.confirmMeasurementOk()"),
           "OK usa o kill-switch do lifecycle");
    check (confirmBody.contains ("applyNoiseStoppedUi()"), "OK atualiza a UI do ruído parado");
    check (confirmBody.contains ("showStage4()"), "OK segue para a Etapa 4");

    const auto perfBody = sourceFromTo (winSrc, "void AutoEqWindow::performMeasurement",
                                        "void AutoEqWindow::applyMeasurement");
    check (perfBody.contains ("showStage3Result()"), "medir abre a tela de conclusão/resultado");
}

// ============================================================================
// Teste 19: separação entre ganho do canal de medição (Input (microfone)) e
// nível do ruído rosa — o Auto-Gain atua SÓ no ganho do Input (bidirecional);
// aborto imediato em clip; cancelar (stop antes do run) retorna na hora.
// ============================================================================
static void testAutoGainSeparatesInputGainFromNoiseLevel()
{
    check (near (autoEqMeasurementGainMinDb(), -12.0), "ganho do Input: mínimo -12 dB");
    check (near (autoEqMeasurementGainMaxDb(), 60.0), "ganho do Input: máximo +60 dB");
    check (near (autoEqClampMeasurementGainDb (-99.0), -12.0), "ganho do Input clampeado em -12 dB");
    check (near (autoEqClampMeasurementGainDb (999.0), 60.0), "ganho do Input clampeado em +60 dB");
    check (autoEqMeasurementGainAvailable (0) && autoEqMeasurementGainAvailable (15),
           "ganho disponível nos canais físicos 1..16");
    check (! autoEqMeasurementGainAvailable (16) && ! autoEqMeasurementGainAvailable (-1),
           "ganho indisponível no Aux estéreo/inválido");
    check (near ((double) autoEqClampNoiseLevel (2.0), 1.0)
               && near ((double) autoEqClampNoiseLevel (-1.0), 0.0),
           "nível do ruído clampeado em 0..1");
    check (paramDef (pGain).headamp && juce::String (paramDef (pGain).tail) == "gain"
               && paramAddress (0, pGain) == "/headamp/01/gain",
           "ganho do Input usa o endereço auditado /headamp/NN/gain (pGain)");

    AutoEqModel model;
    PinkNoiseGenerator noise;
    noise.setLevel (0.3f);
    noise.start (0.0);
    for (int i = 0; i < 64; ++i)
        noise.nextSample();
    check (noise.isActive() && near (noise.level(), 0.3), "ruído rosa ligado em 0.3 antes do Auto-Gain");

    AutoEqEngine engine (model, noise);
    engine.beginAutoGain (-12.0);

    // Sem sinal (rmsDb = -120), sobe o GANHO DO CANAL até o máximo do pré.
    const auto ag = engine.runAutoGain (48000.0, 0.02);
    check (ag.ok && ! ag.clipped, "Auto-Gain conclui sem clip");
    check (ag.recommendedGainDb > -12.0 && near (ag.recommendedGainDb, 60.0, 0.01),
           "Auto-Gain eleva o ganho do canal de medição até +60 dB");
    check (near (engine.autoGainGainDb(), ag.recommendedGainDb),
           "ganho corrente do Auto-Gain exposto à UI");
    check (near (noise.level(), 0.3, 1e-6), "Auto-Gain NÃO altera o nível do ruído rosa");
    check (noise.isActive() && near (noise.currentGain(), 1.0),
           "ruído rosa segue ativo e com ganho próprio intacto");

    // Clip: aborto imediato (sem esperar os 5 s) e recuo de um passo no ganho.
    AutoEqEngine engine2 (model, noise);
    engine2.beginAutoGain (10.0);
    float loud[256];

    for (int i = 0; i < 256; ++i)
        loud[i] = (i % 2 == 0) ? 1.0f : -1.0f;

    engine2.analyzeBlock (loud, 256, 48000.0);
    check (engine2.clipped(), "clip detectado antes do Auto-Gain");

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const auto clippedAg = engine2.runAutoGain (48000.0, 5.0);
    const double elapsed = juce::Time::getMillisecondCounterHiRes() - t0;

    check (clippedAg.clipped, "Auto-Gain marca clip");
    check (elapsed < 250.0, "Auto-Gain aborta imediatamente em clip (não espera os 5 s)");
    check (near (clippedAg.recommendedGainDb, 6.4, 0.01),
           "clip: recua um passo no ganho do canal (10 - 3.6 = 6.4 dB)");
    check (near (noise.level(), 0.3, 1e-6), "clip: nível do ruído rosa permanece intacto");

    // ---- AutoGain BIDIRECIONAL: sinal ALTO sem clip → DIMINUI o ganho ----
    // Sino 1 kHz A=0.5 → RMS ≈ -9 dBFS (ACIMA da faixa de histerese [-21, -15])
    // e pico 0.5 (SEM clip). Partindo de +30 dB, o ganho deve CAIR (não subir).
    AutoEqEngine engine4 (model, noise);
    engine4.beginAutoGain (30.0);
    float hot[256];

    for (int i = 0; i < 256; ++i)
        hot[(size_t) i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                   * 1000.0 * (double) i / 48000.0);

    engine4.analyzeBlock (hot, 256, 48000.0);
    check (! engine4.clipped (), "sinal alto A=0.5 não dispara clip (pico 0.5 < 0.99)");

    const auto hotAg = engine4.runAutoGain (48000.0, 0.02);
    check (hotAg.ok && ! hotAg.clipped, "Auto-Gain em sinal alto conclui sem clip");
    check (hotAg.recommendedGainDb < 26.0,
           "sinal ALTO (RMS ~-9 dBFS > -15): DIMINUI o ganho (bidirecional, partia de +30)");
    check (near (noise.level(), 0.3, 1e-6), "sinal alto: nível do ruído rosa intacto");

    // DENTRO da faixa de histerese (RMS ≈ -18 dBFS = alvo): CONVERGE — o ganho
    // inicial é preservado (nem sobe nem desce).
    AutoEqEngine engine5 (model, noise);
    engine5.beginAutoGain (12.0);
    float okLevel[256];

    for (int i = 0; i < 256; ++i)
        okLevel[(size_t) i] = 0.178f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                         * 1000.0 * (double) i / 48000.0);

    engine5.analyzeBlock (okLevel, 256, 48000.0);
    const auto convAg = engine5.runAutoGain (48000.0, 0.02);
    check (convAg.ok && ! convAg.clipped, "Auto-Gain dentro da faixa conclui sem clip");
    check (near (convAg.recommendedGainDb, 12.0, 0.01),
           "RMS ~-18 dBFS (dentro de [-21, -15]): convergie, ganho intacto");

    // Cancelar (botão removido — clique no próprio Auto-Gain / Voltar / X):
    // stop() antes do runAutoGain não é sobrescrito e retorna na hora.
    AutoEqEngine engine3 (model, noise);
    engine3.beginAutoGain (5.0);
    engine3.stop();
    const double t1 = juce::Time::getMillisecondCounterHiRes();
    const auto cancelled = engine3.runAutoGain (48000.0, 5.0);
    const double elapsedCancel = juce::Time::getMillisecondCounterHiRes() - t1;

    check (! cancelled.ok, "Auto-Gain cancelado não reporta ok");
    check (elapsedCancel < 250.0, "Cancelar retorna imediatamente");
    check (near (cancelled.recommendedGainDb, 5.0, 0.01), "cancelado preserva o ganho corrente");
    check (near (noise.level(), 0.3, 1e-6), "cancelado não altera o ruído rosa");

    // Regressões textuais: motor, UI e Main.
    const auto engSrc = readRepoSource ("Source/AutoEqEngine.cpp");
    const auto agBody = sourceFromTo (engSrc, "AutoEqEngine::AutoGainResult AutoEqEngine::runAutoGain",
                                      "std::array<float, 31> AutoEqEngine::computeThirdOctaveBands");
    check (agBody.isNotEmpty(), "runAutoGain localizado no AutoEqEngine.cpp");
    check (! agBody.contains ("setLevel"), "runAutoGain não mexe no nível do ruído rosa");
    check (! agBody.contains ("noise_"), "runAutoGain não referencia o gerador de ruído");
    check (agBody.contains ("kTargetRmsDb") && agBody.contains ("kDeadbandDb"),
           "runAutoGain BIDIRECIONAL: alvo -18 dBFS + deadband de histerese ±3 dB");
    check (agBody.contains ("gainDb - stepDb") && agBody.contains ("gainDb + stepDb"),
           "runAutoGain BIDIRECIONAL: caminhos de DIMINUIR e AUMENTAR ganho");
    check (! agBody.contains ("juce::MessageManager") && ! agBody.contains ("std::mutex"),
           "runAutoGain: zero UI/lock na thread do Auto-Gain (só atomics + sleep)");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    check (! winSrc.contains ("fromUTF8 (\"Parar / Cancelar\")") && ! winSrc.contains ("onCancelAutoGain"),
           "botão 'Parar / Cancelar' REMOVIDO (cancelar = clique no Auto-Gain / Voltar / X)");

    // Escopo só do corpo do updateAutoGainProgress (termina no comentário do
    // fallback de clip, que vem a seguir e ATENUA o ruído de propósito — não
    // é o Auto-Gain agindo sobre o nível).
    const auto agUi = sourceFromTo (winSrc, "void AutoEqWindow::updateAutoGainProgress()",
                                    "// Fallback de CLIP");
    check (agUi.contains ("applyMeasurementGainDb (db)")
               && agUi.contains ("applyMeasurementGainDb (finalDb)"),
           "UI do Auto-Gain aplica o ganho do canal de medição");
    check (! agUi.contains ("setLevel"), "UI do Auto-Gain não altera o nível do ruído rosa");
    check (agUi.contains ("CLIP RESIDUAL") && agUi.contains ("setAutoGainButtonRunning (false)"),
           "Auto-Gain concluído com clip NÃO declara convergência (residual explícito)");
    check (agUi.contains ("(sem clip)"), "convergência só declarada sem clip");
    check (winSrc.contains ("addMeasurementGainRow (panel"), "controle manual de ganho do Input presente");
    check (winSrc.contains ("addNoiseLevelRow (panel"), "controle manual de nível do ruído presente");
    check (countOccurrences (winSrc, "addMeasurementGainRow (panel") >= 5,
           "ganho do Input visível nas 4 etapas + resultado da medição");
    check (countOccurrences (winSrc, "addNoiseLevelRow (panel") >= 5,
           "nível do ruído visível nas 4 etapas + resultado da medição");
    check (! winSrc.contains ("noiseLevelSlider_->setEnabled (false)"),
           "nível do ruído nunca fica desabilitado dependendo do Auto-Gain");

    const auto mainSrc = readRepoSource ("Source/Main.cpp");
    const auto gainCb = sourceFromTo (mainSrc, "win->onSetMeasurementGain", "win->reopen();");
    check (gainCb.contains ("osc.sendParam (ch, pGain"),
           "Main envia o ganho do Input por /headamp/NN/gain (pGain)");
    check (gainCb.contains ("paramDef (pGain).lo") && gainCb.contains ("paramDef (pGain).hi"),
           "Main clampa o ganho em -12..+60 dB");
}

// ============================================================================
// Teste 20: Etapa 3 mede SOMENTE a saída selecionada na Etapa 1; a validação
// de divergência PEQ|GEQ|TEQ ocorre apenas no clique do botão de medir (nunca
// em "Medir próxima saída" nem ao abrir a etapa).
// ============================================================================
static void testEqValidationOnlyOnSelectedMeasureClick()
{
    check (autoEqEvaluateMeasureGate (-1, 7, AutoEqMode::GEQ, AutoEqMode::GEQ)
               == AutoEqMeasureGate::InvalidOutput, "gate: saída inválida");
    check (autoEqEvaluateMeasureGate (7, 7, AutoEqMode::GEQ, AutoEqMode::GEQ)
               == AutoEqMeasureGate::InvalidOutput, "gate: saída fora da faixa");
    check (autoEqEvaluateMeasureGate (0, 7, AutoEqMode::GEQ, AutoEqMode::GEQ)
               == AutoEqMeasureGate::Ready, "gate: modo igual → pronto (mede direto)");
    check (autoEqEvaluateMeasureGate (0, 7, AutoEqMode::GEQ, AutoEqMode::PEQ)
               == AutoEqMeasureGate::ModeDiverged, "gate: GEQ vs PEQ → divergente");
    check (autoEqEvaluateMeasureGate (2, 7, AutoEqMode::TEQ, AutoEqMode::PEQ)
               == AutoEqMeasureGate::ModeDiverged, "gate: TEQ vs PEQ → divergente");
    check (autoEqEvaluateMeasureGate (6, 7, AutoEqMode::PEQ, AutoEqMode::PEQ)
               == AutoEqMeasureGate::Ready, "gate: PEQ == PEQ → pronto");

    check (autoEqMeasureSelectedButtonLabel ("Bus 3")
               == juce::String::fromUTF8 ("Medir saída selecionada: Bus 3"),
           "botão explícito cita a saída selecionada");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    check (winSrc.isNotEmpty(), "AutoEqWindow.cpp acessível para a regressão da Etapa 3");
    check (! winSrc.contains (juce::String::fromUTF8 ("Medir próxima saída")),
           "janela não usa mais 'Medir próxima saída'");
    check (! winSrc.contains ("onMeasureNext"), "janela não tem mais onMeasureNext");

    const auto s2 = sourceFromTo (winSrc, "void AutoEqWindow::showStage2()",
                                  "void AutoEqWindow::showStage3()");
    check (! s2.contains ("autoEqEvaluateMeasureGate"), "Etapa 2 não valida EQ antes do clique");
    check (s2.contains ("measureBtn_->onClick = [this]"), "Etapa 2 tem botão Medir (navegação)");

    const auto s3 = sourceFromTo (winSrc, "void AutoEqWindow::showStage3()",
                                  "void AutoEqWindow::showStage3Result()");
    check (s3.contains ("autoEqMeasureSelectedButtonLabel (out.name)"),
           "Etapa 3 usa botão explícito da saída selecionada");
    check (s3.contains ("onClick = [this] { startMeasurementForCurrentMode (currentOutputIndex_); }"),
           "clique do botão mede a saída selecionada (dispatcher Stereo/Dual)");
    check (! s3.contains ("autoEqEvaluateMeasureGate"),
           "Etapa 3 não valida EQ ao abrir (só no clique)");

    const auto onMeasure = sourceFromTo (winSrc, "void AutoEqWindow::onMeasureSelectedOutput()",
                                         "void AutoEqWindow::performMeasurement");
    check (onMeasure.contains ("autoEqEvaluateMeasureGate (outIdx, model_.numOutputs(), chosen, actual)"),
           "validação de EQ no clique usa o gate puro");
    check (onMeasure.contains ("onShowManualFallback (out.name, outIdx, chosen, actual)"),
           "divergente → fallback manual no clique");
    check (onMeasure.contains ("performMeasurement (outIdx)"),
           "correto → mede direto sem diálogo extra");

    const auto fallback = sourceFromTo (winSrc, "void AutoEqWindow::onShowManualFallback",
                                        "void AutoEqWindow::confirmMeasurementResult()");
    check (fallback.contains (juce::String::fromUTF8 ("Já mudei — Medir")),
           "diálogo oferece alterar novamente e medir");
    check (fallback.contains ("autoEqBackButtonLabel()"), "diálogo tem Voltar");
    check (fallback.contains ("showStage2()"), "Voltar no diálogo retorna à Etapa 2");
    check (fallback.contains ("autoEqFallbackAction (result)"), "diálogo usa o mapeamento de 3 botões");
}

// ============================================================================
// Teste 21: botão Voltar em todas as etapas/sub-estados/diálogos (exceto
// Etapa 1) e closeButtonPressed() limpando o estado e mantendo o canal de
// MEDIÇÃO fora da reativação de mix/on.
// ============================================================================
static void testBackButtonAndCloseKeepRtaMuted()
{
    check (autoEqBackButtonLabel() == juce::String::fromUTF8 ("Voltar"), "rótulo do botão Voltar");
    check (autoEqBackStageTarget (1) == 0, "Etapa 1 não tem Voltar");
    check (autoEqBackStageTarget (2) == 1, "Voltar da Etapa 2 → Etapa 1");
    check (autoEqBackStageTarget (3) == 2, "Voltar da Etapa 3 → Etapa 2");
    check (autoEqBackStageTarget (4) == 3, "Voltar da Etapa 4 → Etapa 3");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    const auto s1 = sourceFromTo (winSrc, "void AutoEqWindow::showStage1()",
                                  "void AutoEqWindow::showStage2()");
    const auto s2 = sourceFromTo (winSrc, "void AutoEqWindow::showStage2()",
                                  "void AutoEqWindow::showStage3()");
    const auto s3 = sourceFromTo (winSrc, "void AutoEqWindow::showStage3()",
                                  "void AutoEqWindow::showStage3Result()");
    const auto s3r = sourceFromTo (winSrc, "void AutoEqWindow::showStage3Result()",
                                   "void AutoEqWindow::showStage4()");
    const auto s4 = sourceFromTo (winSrc, "void AutoEqWindow::showStage4()",
                                  "void AutoEqWindow::onSelectOutput");

    check (! s1.contains ("addBackButton"), "Etapa 1 não tem Voltar (retorno é início/fechamento)");
    check (s2.contains ("addBackButton") && s2.contains ("showStage1()"),
           "Etapa 2: Voltar funcional → Etapa 1");
    check (s2.contains ("lifecycle_.panicStopPinkNoise()") && s2.contains ("cancelAutoGain()"),
           "Voltar da Etapa 2 silencia e cancela o Auto-Gain");
    check (s3.contains ("addBackButton") && s3.contains ("showStage2()"),
           "Etapa 3: Voltar funcional → Etapa 2");
    check (s3r.contains ("addBackButton") && s3r.contains ("showStage2()"),
           "resultado da Etapa 3: Voltar funcional → Etapa 2");
    check (s4.contains ("addBackButton") && s4.contains ("showStage3()"),
           "Etapa 4: Voltar funcional → Etapa 3");

    const auto fallback = sourceFromTo (winSrc, "void AutoEqWindow::onShowManualFallback",
                                        "void AutoEqWindow::confirmMeasurementResult()");
    check (fallback.contains ("withButton (autoEqBackButtonLabel())"),
           "diálogo de fallback tem Voltar");

    // close()/closeButtonPressed(): limpa estado e mantém o canal de MEDIÇÃO mutado.
    AutoEqLifecycle lc;
    int detachCalls = 0, restoreCalls = 0;
    lc.onDetach = [&] { ++detachCalls; };
    lc.onRestore = [&] { ++restoreCalls; };

    std::array<bool, kNumChannels> mixOn;
    mixOn.fill (true);
    const int measurementCh = 8;
    lc.setMixSnapshot (autoEqCaptureMixOn (mixOn, measurementCh));

    lc.open();
    lc.startNoise (0.6f, 0.0);
    for (int i = 0; i < 128; ++i)
        lc.noise().nextSample();
    check (lc.isNoiseActive(), "fechar: ruído ativo antes");

    const bool closed = lc.close();
    check (closed, "fechar: close() executa uma vez");
    check (! lc.isNoiseActive() && ! lc.isNoiseAttached(),
           "fechar: ruído parado e Player desanexado");
    check (lc.noise().nextSample() == 0.0f && lc.noise().currentGain() == 0.0f,
           "fechar: silêncio imediato");
    check (lc.isClosedOrDestroyed() && lc.isShutdownDone(),
           "fechar: estado limpo e shutdown concluído");
    check (detachCalls == 1, "fechar: detach do Player");
    check (restoreCalls == 1, "fechar: restore seguro chamado");

    const auto restored = lc.restoredMixOn();
    check (! restored[(size_t) measurementCh],
           "fechar: canal de MEDIÇÃO permanece MUTADO (fora de mix/on)");

    bool othersOn = true;
    for (int ch = 0; ch < kNumChannels; ++ch)
        if (ch != measurementCh && ! restored[(size_t) ch])
            othersOn = false;
    check (othersOn, "fechar: demais canais reativados");

    check (! lc.close() && restoreCalls == 1, "fechar: idempotente (restore não repete)");

    // Regressão textual: janela + Main preservam o canal de medição mutado.
    const auto closeBody = sourceFromTo (winSrc, "void AutoEqWindow::closeButtonPressed()",
                                         "void AutoEqWindow::requestShutdown()");
    check (closeBody.contains ("safeShutdown()") && closeBody.contains ("MessageManager::callAsync"),
           "closeButtonPressed: shutdown seguro + destruição assíncrona");

    const auto mainSrc = readRepoSource ("Source/Main.cpp");
    const auto restoreBody = sourceFromTo (mainSrc, "void restoreAutoEqSnapshot()",
                                           "// Atualização pelo próprio app");
    check (restoreBody.contains ("autoEqRestoreMixOnExcludingRta"),
           "Main exclui o canal de medição da reativação de mix/on");
    check (mainSrc.contains ("AutoEqWindow::requestCloseInstance()"),
           "requestQuit fecha o AutoEQ pelo caminho seguro");
}

// ============================================================================
// Teste 22: novo pacote da AutoEqWindow —
//  (a) X superior sempre funcional (conteúdo abaixo da barra de título; close
//      em qualquer etapa com stopTimer + panicStop + restore sem RTA + async);
//  (b) VU meter do Input com pico/hold/CLIP alimentado por atomics do engine;
//  (c) Etapa 3 exige medição válida (Avançar sem medir foca/abre a medição) e
//      toda entrada na Etapa 4 executa panicStopPinkNoise() incondicional;
//  (d) seletor A/B exclusivo (A = Original/Antes, B = Corrigido/Depois);
//  (e) Aplicar / Aplicar e fechar + badge persistente do status da mesa.
// ============================================================================
static void testTopCloseVuStage3AbApplyAndDeskStatus()
{
    // ---------- (a) X superior: conteúdo abaixo da barra de título ----------
    {
        const auto area = autoEqContentAreaForWindow (940, 720, 1, 28, 1, 1);
        check (area.x == 1 && area.y == 28 && area.w == 938 && area.h == 691,
               "área de conteúdo começa em y=28 (abaixo da barra de título)");
        check (autoEqContentClearsTitleBar (area, 28),
               "conteúdo não cobre a barra de título/botão X");
        check (! autoEqContentClearsTitleBar (autoEqContentAreaForWindow (940, 720, 1, 0, 1, 1), 28),
               "conteúdo em y=0 cobriria/interceptaria o X");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        check (winSrc.isNotEmpty(), "AutoEqWindow.cpp acessível para o teste 22");
        check (winSrc.contains ("juce::Rectangle<int> AutoEqWindow::contentBounds()"),
               "contentBounds() calcula a área útil abaixo da barra de título");
        check (winSrc.contains ("getContentComponentBorder()"),
               "contentBounds() usa a borda de conteúdo do DocumentWindow (inclui título)");
        check (winSrc.contains ("autoEqContentAreaForWindow"),
               "contentBounds() usa o helper puro de área de conteúdo");
        check (! winSrc.contains ("content_->setBounds (getLocalBounds())"),
               "painel não preenche mais a janela inteira (não cobre o X)");
        check (countOccurrences (winSrc, "content_->setBounds (contentArea)") >= 5,
               "todas as etapas posicionam o painel abaixo da barra de título");
        check (winSrc.contains ("getCloseButton()"), "janela localiza o botão X nativo");
        check (winSrc.contains ("closeBtn->toFront (false)"),
               "X é trazido à frente após reconstruir a etapa");

        // Fechar em QUALQUER etapa: stopTimer, panicStop incondicional,
        // restore excluindo o canal de medição (permanece mutado) e idempotência.
        const AutoEqLifecycleStage stages[] = {
            AutoEqLifecycleStage::Stage1, AutoEqLifecycleStage::Stage2,
            AutoEqLifecycleStage::Stage3, AutoEqLifecycleStage::Stage4
        };

        for (const auto st : stages)
        {
            AutoEqLifecycle lc;
            int detachCalls = 0, restoreCalls = 0;
            lc.onDetach = [&] { ++detachCalls; };
            lc.onRestore = [&] { ++restoreCalls; };

            std::array<bool, kNumChannels> mixOn;
            mixOn.fill (true);
            const int measurementCh = 5;
            lc.setMixSnapshot (autoEqCaptureMixOn (mixOn, measurementCh));

            lc.open();
            lc.setStage (st);
            lc.startNoise (0.7f, 0.2f);
            for (int i = 0; i < 64; ++i)
                lc.noise().nextSample();
            check (lc.isNoiseActive(), "X em qualquer etapa: ruído ativo antes de fechar");

            check (lc.close(), "X em qualquer etapa: close() executa shutdown");
            check (! lc.isNoiseActive() && ! lc.isNoiseAttached(),
                   "X em qualquer etapa: ruído parado e Player desanexado");
            check (lc.noise().nextSample() == 0.0f && lc.noise().currentGain() == 0.0f,
                   "X em qualquer etapa: silêncio imediato (sem fade)");
            check (lc.isClosedOrDestroyed() && lc.isShutdownDone(),
                   "X em qualquer etapa: estado limpo e shutdown concluído");
            check (detachCalls == 1 && restoreCalls == 1,
                   "X em qualquer etapa: detach + restore uma vez");
            check (! lc.restoredMixOn()[(size_t) measurementCh],
                   "X em qualquer etapa: canal de MEDIÇÃO permanece mutado");
            check (! lc.close() && restoreCalls == 1,
                   "X em qualquer etapa: fechamento idempotente");
        }

        const auto safeBody = sourceFromTo (winSrc, "void AutoEqWindow::safeShutdown()",
                                            "void AutoEqWindow::resized()");
        check (safeBody.contains ("stopTimer()"), "safeShutdown para os Timers");
        check (safeBody.contains ("lifecycle_.panicStopPinkNoise()"),
               "safeShutdown executa panicStop incondicional");
        check (safeBody.contains ("lifecycle_.close()"),
               "safeShutdown faz restore seguro (canal RTA mutado)");
        const auto closeBody = sourceFromTo (winSrc, "void AutoEqWindow::closeButtonPressed()",
                                             "void AutoEqWindow::requestShutdown()");
        check (closeBody.contains ("safeShutdown()")
                   && closeBody.contains ("MessageManager::callAsync")
                   && closeBody.contains ("delete dying"),
               "X superior: shutdown seguro + destruição assíncrona sem bloquear rede");
    }

    // ---------- (b) VU meter do Input: pico/hold/CLIP por atomics ----------
    {
        check (near ((double) autoEqBlockPeakDb (nullptr, 0), (double) kAutoEqVuFloorDb),
               "VU: sem amostras → piso -120 dBFS");

        float quiet[128];
        for (int i = 0; i < 128; ++i)
            quiet[i] = (i % 2 == 0) ? 0.1f : -0.1f;

        const float quietPeak = autoEqBlockPeakLinear (quiet, 128);
        check (near ((double) quietPeak, 0.1, 1e-5), "VU: pico linear do bloco");
        check (! autoEqIsClipPeak (quietPeak), "VU: sinal baixo não é clip");
        check (near ((double) autoEqBlockPeakDb (quiet, 128), -20.0, 0.05),
               "VU: pico em dBFS (-20 dBFS para 0.1 linear)");

        float loud[128];
        for (int i = 0; i < 128; ++i)
            loud[i] = (i % 2 == 0) ? 1.0f : -1.0f;

        check (autoEqIsClipPeak (autoEqBlockPeakLinear (loud, 128)),
               "VU: pico 1.0 é clip/saturação");

        AutoEqVuMeterState vu;
        check (! vu.clip && near ((double) vu.peakDb, (double) kAutoEqVuFloorDb),
               "VU: estado inicial sem clip");
        check (! vu.update (-20.0f, false, 1000.0), "VU: bloco limpo não dispara clip");
        check (near ((double) vu.peakDb, -20.0, 0.01)
                   && near ((double) vu.heldPeakDb, -20.0, 0.01) && ! vu.clip,
               "VU: pico e hold atualizados sem clip");
        vu.update (-30.0f, false, 1100.0);
        check (near ((double) vu.heldPeakDb, -20.0, 0.01),
               "VU: hold retém o pico máximo durante a janela de hold");
        check (vu.update (-0.05f, true, 1200.0),
               "VU: bloco saturado retorna clip imediato");
        check (vu.clip && near ((double) vu.heldPeakDb, 0.0, 0.01),
               "VU: CLIP latch + hold no topo");
        vu.update (-40.0f, false, 6000.0);
        check (vu.clip, "VU: CLIP permanece latched até reset");
        vu.reset();
        check (! vu.clip && near ((double) vu.peakDb, (double) kAutoEqVuFloorDb),
               "VU: reset limpa pico/hold/CLIP");

        const auto warning = autoEqVuClipWarning();
        check (warning.contains ("CLIP") && warning.contains (juce::String::fromUTF8 ("medição")),
               "VU: aviso claro de que clip afeta/invalida a medição");

        // Engine: pico/clip por bloco via atomics (fora da audio callback).
        AutoEqModel model;
        PinkNoiseGenerator noise;
        AutoEqEngine engine (model, noise);
        engine.analyzeBlock (loud, 128, 48000.0);
        check (near ((double) engine.peakDb(), 0.0, 0.05),
               "engine expõe pico do bloco em dBFS (atomics) para o VU");
        check (engine.blockClipped() && engine.clipped(),
               "engine marca clip/saturação do bloco");
        check (engine.consumeBlockClip() && ! engine.blockClipped(),
               "clip por bloco é consumido uma vez pela UI do VU");
        engine.resetVu();
        check (near ((double) engine.peakDb(), -120.0) && ! engine.clipped()
                   && ! engine.blockClipped(),
               "resetVu limpa pico/hold/CLIP do engine");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        check (winSrc.contains ("class AutoEqVuMeterComponent"),
               "janela tem componente de VU meter do Input");
        check (winSrc.contains ("vuState_.update (engine_.peakDb(), engine_.consumeBlockClip(), nowMs)"),
               "VU é alimentado pelos atomics do engine na message thread");
        check (winSrc.contains ("autoEqVuClipWarning()"),
               "janela emite o aviso de clip/saturação");
        check (winSrc.contains ("CLIP / SATURA") || winSrc.contains ("SATURAÇÃO"),
               "VU desenha indicador claro de CLIP / SATURAÇÃO");
        check (winSrc.contains ("vu->setBounds") && winSrc.contains ("addMeasurementGainRow"),
               "VU fica na mesma linha do ganho manual do Input");
        check (winSrc.contains ("updateVuMeter();"),
               "timer/updateMeters atualiza o VU meter");
    }

    // ---------- (c) Etapa 3: medição obrigatória + panicStop na Etapa 4 ----------
    {
        check (autoEqEvaluateStage3Advance (false, -1, 0) == AutoEqStage3Advance::BlockedNoMeasurement,
               "Etapa 3: sem medição → avanço bloqueado");
        check (autoEqEvaluateStage3Advance (true, 1, 0) == AutoEqStage3Advance::BlockedNoMeasurement,
               "Etapa 3: medição de outra saída não libera a saída selecionada");
        check (autoEqEvaluateStage3Advance (true, 0, 0) == AutoEqStage3Advance::Allowed,
               "Etapa 3: medição válida da saída selecionada → liberado");
        check (autoEqHasValidMeasurementForSelected (true, 3, 3), "gate: saída medida == selecionada");
        check (autoEqStage3BlockedMessage().contains (juce::String::fromUTF8 ("Medição obrigatória")),
               "mensagem clara de medição obrigatória");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto s3 = sourceFromTo (winSrc, "void AutoEqWindow::showStage3()",
                                      "void AutoEqWindow::showStage3Result()");
        check (s3.contains ("nextBtn->onClick = [this] { onAdvanceFromStage3(); }"),
               "Avançar da Etapa 3 passa pelo gate de medição obrigatória");
        check (! s3.contains ("nextBtn->onClick = [this] { showStage4(); }"),
               "Avançar não chama showStage4() diretamente");
        check (s3.contains ("stage3MeasureBtn_ = measureBtn;"),
               "botão de medir da saída é referenciado para foco automático");
        check (s3.contains ("stage3HintLabel_ = stage3Hint;"),
               "aviso de medição obrigatória tem label na Etapa 3");

        const auto adv = sourceFromTo (winSrc, "void AutoEqWindow::onAdvanceFromStage3()",
                                       "void AutoEqWindow::setAbSide");
        check (adv.contains ("autoEqEvaluateStage3Advance (hasMeasurement_, lastMeasuredOutputIndex_, currentOutputIndex_)"),
               "handler usa o gate puro com a saída selecionada");
        const auto blocked = sourceFromTo (adv, "case AutoEqStage3Advance::BlockedNoMeasurement",
                                           "case AutoEqStage3Advance::Allowed");
        check (! blocked.contains ("showStage4()"),
               "bloqueado NUNCA avança para a Etapa 4 vazia");
        check (blocked.contains ("grabKeyboardFocus()"),
               "bloqueado foca o botão de medir a saída selecionada");
        check (blocked.contains ("onMeasureSelectedOutput()"),
               "bloqueado abre automaticamente o fluxo de medição");
        check (blocked.contains ("autoEqStage3BlockedMessage()"),
               "bloqueado exibe aviso claro");
        check (adv.contains ("showStage4()"),
               "liberado com medição válida segue para a Etapa 4");

        const auto s4 = sourceFromTo (winSrc, "void AutoEqWindow::showStage4()",
                                      "void AutoEqWindow::onSelectOutput");
        check (s4.contains ("lifecycle_.panicStopPinkNoise()"),
               "toda entrada na Etapa 4 executa panicStopPinkNoise() incondicional");
        check (s4.indexOf ("lifecycle_.panicStopPinkNoise()") < s4.indexOf ("new juce::Component()"),
               "panicStop acontece no início da montagem da Etapa 4 (sempre)");
        const auto advStage = sourceFromTo (winSrc, "void AutoEqWindow::advanceToStage",
                                            "void AutoEqWindow::safeShutdown()");
        check (advStage.contains ("case 4: onAdvanceFromStage3();"),
               "advanceToStage(4) também passa pelo gate/panicStop");
        const auto confirmBody = sourceFromTo (winSrc, "void AutoEqWindow::confirmMeasurementResult()",
                                               "void AutoEqWindow::onReset()");
        check (confirmBody.contains ("lifecycle_.confirmMeasurementOk()")
                   && confirmBody.contains ("showStage4()"),
               "OK para o ruído e segue para a Etapa 4 (panicStop incondicional)");
        const auto perfBody = sourceFromTo (winSrc, "void AutoEqWindow::performMeasurement",
                                            "void AutoEqWindow::applyMeasurement");
        check (perfBody.contains ("lastMeasuredOutputIndex_ = outputIndex")
                   && perfBody.contains ("stage3BlockedHint_ = false"),
               "medição registra a saída medida e limpa o aviso de bloqueio");
    }

    // ---------- (d) A/B: seletor exclusivo de dois segmentos ----------
    {
        check (autoEqABSideLabel (AutoEqABSide::OriginalA)
                   == juce::String::fromUTF8 ("A (Original / Antes)"),
               "A/B: rótulo A = Original / Antes");
        check (autoEqABSideLabel (AutoEqABSide::CorrectedB)
                   == juce::String::fromUTF8 ("B (Corrigido / Depois)"),
               "A/B: rótulo B = Corrigido / Depois");
        check (autoEqABSideForClick (AutoEqABSide::CorrectedB, false) == AutoEqABSide::OriginalA,
               "A/B: clicar A seleciona Original/Antes");
        check (autoEqABSideForClick (AutoEqABSide::OriginalA, true) == AutoEqABSide::CorrectedB,
               "A/B: clicar B seleciona Corrigido/Depois");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto s4 = sourceFromTo (winSrc, "void AutoEqWindow::showStage4()",
                                      "void AutoEqWindow::onSelectOutput");
        check (! s4.contains ("juce::ToggleButton (juce::String::fromUTF8 (\"A/B\"))"),
               "checkbox A/B foi removido");
        check (s4.contains ("autoEqABSideLabel (AutoEqABSide::OriginalA)")
                   && s4.contains ("autoEqABSideLabel (AutoEqABSide::CorrectedB)"),
               "Etapa 4 usa rótulos explícitos A e B");
        check (countOccurrences (s4, "new AutoEqABSegment()") == 2,
               "Etapa 4 tem exatamente dois segmentos exclusivos A e B");
        check (s4.contains ("setAbSide (AutoEqABSide::OriginalA)")
                   && s4.contains ("setAbSide (AutoEqABSide::CorrectedB)"),
               "segmentos A e B atualizam o lado ativo no clique");
        check (countOccurrences (s4, "setAbSide (bypassBtn->getToggleState()") == 1,
               "Bypass sincroniza com o seletor A/B exclusivo");

        const auto setAb = sourceFromTo (winSrc, "void AutoEqWindow::setAbSide",
                                         "void AutoEqWindow::refreshAbUi");
        check (setAb.contains ("abSide_ = side"), "A/B: clique atualiza o estado ativo");
        check (setAb.contains ("bypass_ = (side == AutoEqABSide::OriginalA)"),
               "A/B: A equivale a original (bypass) e B à correção");
        check (setAb.contains ("refreshAbUi()"), "A/B: alternância atualiza a UI imediatamente");

        const auto refreshAb = sourceFromTo (winSrc, "void AutoEqWindow::refreshAbUi",
                                             "void AutoEqWindow::applyCorrectionNow");
        check (refreshAb.contains ("setSelected (originalA)")
                   && refreshAb.contains ("setSelected (! originalA)"),
               "A/B: seleção é exclusiva (um ativo, outro apagado)");
        check (refreshAb.contains ("setAbActive (abSide_)"),
               "A/B: gráfico destaca imediatamente o lado ativo");
        check (winSrc.contains ("class AutoEqABSegment"),
               "segmento A/B é componente próprio com preenchimento + borda");
        check (winSrc.contains ("selected_ ? MixerTheme::focus")
                   && winSrc.contains ("drawRoundedRectangle (r, 5.0f, selected_ ? 2.2f : 1.0f)"),
               "segmento selecionado tem cor de preenchimento + borda em destaque");
    }

    // ---------- (e) Aplicar / Aplicar e fechar + badge de status da mesa ----------
    {
        check (autoEqApplyLabel() == juce::String::fromUTF8 ("Aplicar"), "rótulo Aplicar");
        check (autoEqApplyAndCloseLabel() == juce::String::fromUTF8 ("Aplicar e fechar"),
               "rótulo Aplicar e fechar");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::NotAppliedLocal)
                   == juce::String::fromUTF8 ("Mesa: não aplicado (apenas local)"),
               "badge: não aplicado (apenas local)");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::SentUnconfirmed)
                   == juce::String::fromUTF8 ("Mesa: enviado sem confirmação (verifique no app/mesa)"),
               "badge: enviado sem confirmação");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::Applied)
                   == juce::String::fromUTF8 ("Mesa: aplicado"),
               "badge: aplicado");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::RestoredPending)
                   == juce::String::fromUTF8 ("Mesa: restaurado / pendente"),
               "badge: restaurado / pendente");

        check (autoEqDeskStatusOnBypass (AutoEqDeskStatus::Applied, true, true)
                   == AutoEqDeskStatus::RestoredPending,
               "Bypass ligado → restaurado / pendente");
        check (autoEqDeskStatusOnBypass (AutoEqDeskStatus::Applied, false, true)
                   == AutoEqDeskStatus::Applied,
               "Bypass desligado → volta ao aplicado");
        check (autoEqDeskStatusOnBypass (AutoEqDeskStatus::Applied, false, false)
                   == AutoEqDeskStatus::RestoredPending,
               "Bypass com Manter correção desmarcado → restaurado / pendente");
        check (autoEqDeskStatusOnReset (AutoEqDeskStatus::Applied) == AutoEqDeskStatus::RestoredPending
                   && autoEqDeskStatusOnReset (AutoEqDeskStatus::SentUnconfirmed) == AutoEqDeskStatus::RestoredPending
                   && autoEqDeskStatusOnReset (AutoEqDeskStatus::NotAppliedLocal) == AutoEqDeskStatus::NotAppliedLocal,
               "Zerar: aplicado/enviado → restaurado / pendente; local → local");
        check (autoEqDeskStatusOnKeepChange (AutoEqDeskStatus::Applied, true) == AutoEqDeskStatus::Applied
                   && autoEqDeskStatusOnKeepChange (AutoEqDeskStatus::Applied, false) == AutoEqDeskStatus::RestoredPending,
               "Manter correção ao sair atualiza o status");
        check (autoEqDeskStatusCurrent (AutoEqDeskStatus::Applied, false, true) == AutoEqDeskStatus::Applied
                   && autoEqDeskStatusCurrent (AutoEqDeskStatus::Applied, true, true) == AutoEqDeskStatus::RestoredPending
                   && autoEqDeskStatusCurrent (AutoEqDeskStatus::Applied, false, false) == AutoEqDeskStatus::RestoredPending,
               "status atual combina último Aplicar + Bypass/A-B + Manter correção");
        check (autoEqApplyAndCloseAction (true) == AutoEqApplyCloseAction::KeepAndClose,
               "Aplicar e fechar com Manter correção marcado → mantém e fecha");
        check (autoEqApplyAndCloseAction (false) == AutoEqApplyCloseAction::RestoreAndClose,
               "Aplicar e fechar com Manter correção desmarcado → restaura e fecha");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto s4 = sourceFromTo (winSrc, "void AutoEqWindow::showStage4()",
                                      "void AutoEqWindow::onSelectOutput");
        check (! s4.contains (juce::String::fromUTF8 ("Parar ruído")),
               "Etapa 4 não tem mais o botão Parar ruído");
        check (s4.contains ("autoEqApplyLabel()") && s4.contains ("autoEqApplyAndCloseLabel()"),
               "Etapa 4 tem botões Aplicar e Aplicar e fechar");
        check (s4.contains ("applyBtn->onClick = [this] { applyCorrectionNow(); }"),
               "Aplicar aplica/envia sem fechar");
        check (s4.contains ("applyCloseBtn->onClick = [this] { onApplyAndClose(); }"),
               "Aplicar e fechar usa o handler que fecha com segurança");
        check (s4.indexOf ("applyBtn->setBounds") < s4.indexOf ("applyCloseBtn->setBounds"),
               "Aplicar fica antes de Aplicar e fechar, no canto inferior direito");
        check (s4.contains ("deskStatusLabel_ = deskBadge"),
               "Etapa 4 tem badge persistente de status da mesa");
        check (s4.contains ("autoEqDeskStatusCurrent (lastAppliedStatus_, bypass_, keepCorrection_)")
                   && s4.contains ("autoEqDeskStatusLabel (deskStatus_)"),
               "badge da mesa é atualizado ao alterar Bypass/A-B/Manter correção");

        const auto applyNow = sourceFromTo (winSrc, "void AutoEqWindow::applyCorrectionNow()",
                                            "void AutoEqWindow::onApplyAndClose()");
        check (applyNow.contains ("panicStopPinkNoise();"),
               "Aplicar executa panicStop incondicional antes de aplicar/enviar");
        check (applyNow.contains ("applyNativeToDesk()") && applyNow.contains ("applyFxToDesk (false)"),
               "Aplicar despacha GEQ nativo (primário) ou Slot FX (secundário)");
        check (applyNow.contains ("updateDeskStatusUi()"),
               "Aplicar atualiza o badge da mesa");

        const auto applyClose = sourceFromTo (winSrc, "void AutoEqWindow::onApplyAndClose()",
                                              "void AutoEqWindow::updateDeskStatusUi()");
        check (applyClose.contains ("autoEqApplyAndCloseAction (keepCorrection_)"),
               "Aplicar e fechar respeita Manter correção ao sair");
        check (applyClose.contains ("applyCorrectionNow()"),
               "Aplicar e fechar também executa o panicStop incondicional");
        check (applyClose.contains ("RestoreAndClose")
                   && applyClose.contains ("AutoEqDeskStatus::RestoredPending"),
               "Aplicar e fechar restaura quando Manter correção está desmarcado");
        check (applyClose.contains ("closeButtonPressed()"),
               "Aplicar e fechar fecha com segurança (shutdown + async)");

        const auto resetBody = sourceFromTo (winSrc, "void AutoEqWindow::onReset()",
                                             "void AutoEqWindow::onReMeasure()");
        check (resetBody.contains ("autoEqDeskStatusOnReset (lastAppliedStatus_)")
                   && resetBody.contains ("autoEqDeskStatusLabel (deskStatus_)"),
               "Zerar atualiza o badge da mesa");
        check (winSrc.contains ("void AutoEqWindow::updateDeskStatusUi()")
                   && winSrc.contains ("deskStatusLabel_->setText (autoEqDeskStatusLabel (deskStatus_)"),
               "badge persistente usa exatamente os rótulos de status");

        const auto mainSrc = readRepoSource ("Source/Main.cpp");
        check (mainSrc.contains ("win->onSendEqSet = "),
               "Main conecta o callback de escrita do GEQ nativo");
        check (mainSrc.contains ("win->onRequestOutputEqState = ")
                   && mainSrc.contains ("win->onGetOutputEqValue = "),
               "Main conecta readback do GEQ nativo (snapshot + verificação)");
        check (mainSrc.contains ("win->onGetConsoleModel = "),
               "Main expõe o modelo da mesa (bloqueio X32/M32 no nativo)");
    }
}

// ============================================================================
// Teste 23: bugs da bancada (Midas MR18) —
//  (a) sincronia do checkbox +48V ao trocar de canal (readback confirmado da
//      mesa x último valor enviado/cacheado, sem SET automático);
//  (b) VU meter com ballística de ataque/queda e ciclo de vida correto após
//      fechar no X e reabrir (sem zero morto), com liberação total no fechamento;
//  (c) Aplicar no Main LR: sem OSC de EQ 31 bandas → badge explícito de NÃO
//      aplicação + caminhos explícitos (PEQ nativo aproximado / exportação CSV).
// ============================================================================
static void testPhantomSyncVuLifecycleAndMainLrApply()
{
    // ---------- (a) +48V: status sincero confirmado x cacheado ----------
    check (autoEqPhantomSyncStatus (3, true, true)
               .contains (juce::String::fromUTF8 ("confirmado pela mesa")),
           "+48V confirmado pela mesa: status cita readback/xremote");
    check (autoEqPhantomSyncStatus (3, false, false)
               .contains (juce::String::fromUTF8 ("sem confirmação do firmware")),
           "+48V sem readback: status declara último valor enviado/cacheado");
    check (autoEqPhantomSyncStatus (16, true, false).contains ("canal 16"),
           "+48V: número do canal (1-based) no status");

    // ---------- (b) Ballística do VU: ataque rápido, queda suave ----------
    check (near ((double) autoEqVuBallisticStep (-60.0f, 0.0f, 0.0), 0.0, 0.001),
           "VU: dt<=0 assume o alvo (reabertura não gruda no zero)");

    float d = -60.0f;
    for (int i = 0; i < 50; ++i)
        d = autoEqVuBallisticStep (d, 0.0f, 16.0);
    check (d > -1.0f, "VU: ataque sobe rápido até o pico");

    float r = 0.0f;
    r = autoEqVuBallisticStep (r, -60.0f, 16.0);
    r = autoEqVuBallisticStep (r, -60.0f, 16.0);
    check (r > -10.0f, "VU: queda lenta (barra desliza suavemente)");

    check (autoEqVuBallisticStep (-130.0f, -200.0f, 16.0) >= kAutoEqVuFloorDb,
           "VU: clamp no piso (-120 dBFS)");
    check (autoEqVuBallisticStep (10.0f, 0.0f, 16.0) <= 0.0f,
           "VU: clamp no teto (0 dBFS)");

    // Ciclo de vida puro: fechar no X + reabrir com o mesmo lifecycle.
    {
        AutoEqLifecycle lc;
        int detachCalls = 0, restoreCalls = 0;
        lc.onDetach = [&] { ++detachCalls; };
        lc.onRestore = [&] { ++restoreCalls; };

        std::array<bool, kNumChannels> mixOn;
        mixOn.fill (true);
        lc.setMixSnapshot (autoEqCaptureMixOn (mixOn, 9));

        lc.open();
        lc.startNoise (0.6f, 0.0);
        for (int i = 0; i < 64; ++i)
            lc.noise().nextSample();
        check (lc.isNoiseActive(), "VU/ciclo: ruído ativo antes de fechar");

        lc.close();
        check (! lc.isNoiseActive() && detachCalls == 1 && restoreCalls == 1,
               "VU/ciclo: fechar no X para o ruído e desanexa/restore uma vez");
        check (! lc.restoredMixOn()[(size_t) 9],
               "VU/ciclo: canal de medição permanece mutado no restore");

        AutoEqVuMeterState vu;
        check (vu.update (-3.0f, true, 100.0), "VU: clip detectado antes de fechar");
        vu.reset();
        check (! vu.clip && near ((double) vu.peakDb, (double) kAutoEqVuFloorDb),
               "VU: reset na reabertura limpa pico/hold/CLIP");

        lc.open();
        check (lc.isWindowOpen() && ! lc.isShutdownDone() && ! lc.isNoiseActive(),
               "VU/ciclo: reabrir devolve estado limpo (ruído desligado)");
        lc.startNoise (0.5f, 0.0);
        check (lc.isNoiseActive() && lc.isNoiseAttached(),
               "VU/ciclo: captura/injeção voltam a operar após reabrir");
        lc.close();
    }

    // ---------- (c) GEQ nativo das saídas: coberto a fundo no Teste 25
    // (testNativeOutputGeq). O destino primário AGORA É o GEQ nativo (Main LR /
    // Bus 1–6) via OSC real ({out}/eq/{on,mode}, {out}/geq/{banda}, confirmado
    // por sonda em hardware MR18V2 fw 1.26). O antigo "fallback manual Main LR"
    // (autoEqMainLrApplyPlan / LrNotApplied / PEQ aproximado / CSV) foi
    // REMOVIDO. Aqui ficam só as regressões dos 4 status de badge.
    {
        // Regressões: os 4 status originais seguem intactos.
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::NotAppliedLocal)
                   == juce::String::fromUTF8 ("Mesa: não aplicado (apenas local)"),
               "regressão: badge não aplicado (apenas local)");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::SentUnconfirmed)
                   == juce::String::fromUTF8 ("Mesa: enviado sem confirmação (verifique no app/mesa)"),
               "regressão: badge enviado sem confirmação");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::Applied) == juce::String::fromUTF8 ("Mesa: aplicado"),
               "regressão: badge aplicado");
        check (autoEqDeskStatusLabel (AutoEqDeskStatus::RestoredPending)
                   == juce::String::fromUTF8 ("Mesa: restaurado / pendente"),
               "regressão: badge restaurado / pendente");
    }

    // ---------- Regressões textuais: OSC, Main e janela ----------
    {
        const auto oscSrc = readRepoSource ("Source/MR18Osc.h");
        check (oscSrc.contains ("requestPhantomState"), "MR18Osc: leitura pontual de +48V");
        check (oscSrc.contains ("phantomReadback[pch]"),
               "MR18Osc: readback confirmado registrado no recebimento (xremote/query)");
        check (oscSrc.contains ("phantomReadback.erase (ch)"),
               "MR18Osc: SET de phantom invalida a confirmação até novo readback");
        check (oscSrc.contains ("phantomPending"), "MR18Osc: fila própria de leituras de +48V");
        check (oscSrc.contains ("/headamp/"), "MR18Osc: endereço /headamp/NN/phantom");

        const auto mainSrc = readRepoSource ("Source/Main.cpp");
        check (mainSrc.contains ("win->onGetPhantomConfirmed"), "Main: flag de confirmação do +48V");
        check (mainSrc.contains ("win->onRequestPhantomState"), "Main: callback de leitura do +48V");
        check (mainSrc.contains ("osc.requestPhantomState (ch)"),
               "Main: troca de canal pede LEITURA (query), nunca SET automático");
        check (mainSrc.contains ("win->onSendEqSet = "),
               "Main: conecta a escrita do GEQ nativo");
        check (mainSrc.contains ("osc.sendEqSet (address, value, asInt)"),
               "Main: encaminha a escrita OSC do GEQ nativo");

        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        check (winSrc.contains ("autoEqPhantomSyncStatus (ch + 1, on, confirmed)"),
               "janela: status sincero do +48V ao trocar/reabrir canal");
        check (winSrc.contains ("onRequestPhantomState (model_.rtaChannel())"),
               "janela: troca de canal/reabertura pedem leitura do +48V");
        check (winSrc.contains ("refreshPhantomReadbackUi()"),
               "janela: timer ressincroniza +48V quando a mesa responde");
        check (winSrc.contains ("autoEqVuBallisticStep (displayDb_, peakDb, dtMs)"),
               "janela: barra do VU suavizada com ballística");
        check (winSrc.contains ("firstUpdate_ = false"),
               "janela: VU assume o valor atual na reabertura (nunca zero morto)");
        check (winSrc.contains ("applyNativeToDesk()"),
               "janela: Aplicar despacha o GEQ nativo (destino primário)");
        check (winSrc.contains ("restoreNativeToDesk()"),
               "janela: restore seguro do GEQ nativo (snapshot)");
        check (winSrc.contains ("startNativeMeasureFlow()"),
               "janela: sequência de medição nativa (snapshot→insert→flat→ruído)");

        const auto safeBody = sourceFromTo (winSrc, "void AutoEqWindow::safeShutdown()",
                                            "void AutoEqWindow::resized()");
        check (safeBody.contains ("stopTimer()")
                   && safeBody.contains ("lifecycle_.panicStopPinkNoise()")
                   && safeBody.contains ("lifecycle_.close()"),
               "fechamento: timers + panicStop + restore (canal RTA mutado)");
        check (safeBody.contains ("onFetchRtaSamples = nullptr")
                   && safeBody.contains ("onFetchReferenceSamples = nullptr"),
               "fechamento: captura/injeção do Player liberadas (sem ponteiro pendurado)");

        const auto reopenBody = sourceFromTo (winSrc, "void AutoEqWindow::reopen()",
                                              "void AutoEqWindow::destroyContent()");
        check (reopenBody.contains ("engine_.resetVu()") && reopenBody.contains ("vuState_.reset()"),
               "reabertura: pico/hold/CLIP do VU e do engine zerados");
        check (reopenBody.contains ("onRequestPhantomState (model_.rtaChannel())"),
               "reabertura: leitura do +48V do canal de medição");

        const auto timerBody = sourceFromTo (winSrc, "void AutoEqWindow::timerCallback()",
                                             "void AutoEqWindow::updateLiveGraph()");
        check (timerBody.contains ("refreshPhantomReadbackUi()"),
               "timer: ressincroniza +48V com readback da mesa");
        check (timerBody.contains ("engine_.analyzeBlock") && timerBody.contains ("updateMeters()"),
               "timer: VU alimentado em todas as etapas (ring buffers do Player)");
        check (winSrc.contains ("updateVuMeter();"),
               "timer: updateMeters atualiza o VU meter");
    }
}

// ============================================================================
// Teste 24: aplicação DIRETA na Midas MR18 via Slot de FX (Stereo/Dual
// Graphic EQ) — endereços OSC reais da família X-Air/MR18 (catálogo
// verificado em hardware XR18 fw 1.26): /fx/N/type (27=Dual, 28=Stereo),
// /fx/N/par/NN (escala lin -15..+15, flat=0.5), /lr|/bus/insert/{sel,on}.
// Inclui: medição Dual (L e R), snapshot de Restore, badge honesto com
// contagem de comandos / endereço exato falho e confirmação por readback.
// ============================================================================
static void testFxSlotDirectApply()
{
    // ---- Tipos de engine e endereços reais ----
    check (autoEqFxTypeForMode (AutoEqFxMode::Stereo) == 28, "Stereo Graphic EQ = type 28");
    check (autoEqFxTypeForMode (AutoEqFxMode::Dual) == 27, "Dual Graphic EQ = type 27");
    check (autoEqFxTypeAddress (2) == "/fx/2/type", "tipo do slot: /fx/N/type");
    check (autoEqFxParAddress (1, 1) == "/fx/1/par/01", "par zero-padded 01");
    check (autoEqFxParAddress (1, 32) == "/fx/1/par/32", "master Stereo = par 32");
    check (autoEqFxParAddress (4, 64) == "/fx/4/par/64", "master Dual R = par 64");
    check (autoEqLrInsertSelAddress() == "/lr/insert/sel", "insert sel do Main LR");
    check (autoEqLrInsertOnAddress() == "/lr/insert/on", "insert on do Main LR");
    check (autoEqBusInsertSelAddress (3) == "/bus/3/insert/sel", "insert sel do Bus 3");
    check (autoEqBusInsertOnAddress (3) == "/bus/3/insert/on", "insert on do Bus 3");

    // ---- Escala GEQ (lin -15..+15 dB; 0.5 = flat) ----
    check (near ((double) autoEqGeqDbToOsc01 (0.0f), 0.5), "0 dB = 0.5 (flat)");
    check (near ((double) autoEqGeqDbToOsc01 (3.0f), 0.6, 1e-4), "+3 dB = 0.6");
    check (near ((double) autoEqGeqDbToOsc01 (-15.0f), 0.0), "-15 dB = 0.0");
    check (near ((double) autoEqGeqDbToOsc01 (-20.0f), 0.0), "abaixo de -15 clampeia");
    check (near ((double) autoEqGeqOsc01ToDb (0.5f), 0.0), "0.5 volta a 0 dB");
    check (near ((double) autoEqGeqOsc01ToDb (1.0f), 15.0), "1.0 volta a +15 dB");

    // ---- Índice dos pars (Stereo 31+master; Dual L/R + masters) ----
    check (autoEqFxBandParIndex (AutoEqFxMode::Stereo, 0, false) == 1, "Stereo banda 0 = par 1");
    check (autoEqFxBandParIndex (AutoEqFxMode::Stereo, 30, false) == 31, "Stereo banda 30 = par 31");
    check (autoEqFxMasterParIndex (AutoEqFxMode::Stereo, false) == 32, "master Stereo = 32");
    check (autoEqFxBandParIndex (AutoEqFxMode::Dual, 0, false) == 1, "Dual L banda 0 = par 1");
    check (autoEqFxMasterParIndex (AutoEqFxMode::Dual, false) == 32, "Dual master L = 32");
    check (autoEqFxBandParIndex (AutoEqFxMode::Dual, 0, true) == 33, "Dual R banda 0 = par 33");
    check (autoEqFxBandParIndex (AutoEqFxMode::Dual, 30, true) == 63, "Dual R banda 30 = par 63");
    check (autoEqFxMasterParIndex (AutoEqFxMode::Dual, true) == 64, "Dual master R = 64");

    // ---- Valores do seletor de insert ----
    check (autoEqLrInsertSelValue (2) == 2, "Main LR: slot estéreo 1..4 (fxstereo)");
    check (autoEqBusInsertSelValue (1) == 1, "Bus: Fx1A = 1 (fxslot)");
    check (autoEqBusInsertSelValue (2) == 3, "Bus: Fx2A = 3");
    check (autoEqBusInsertSelValue (4) == 7, "Bus: Fx4A = 7");

    // ---- Plano de aplicação: passos, ordem e clamps ----
    std::array<float, 31> gl {};
    std::array<float, 31> gr {};
    gl.fill (0.0f);
    gr.fill (0.0f);
    gl[0] = -20.0f;   // clamp -> -15
    gl[5] = -12.0f;
    gl[17] = 3.0f;
    gr[5] = 2.0f;

    const auto stereo = autoEqBuildFxApplySteps (1, AutoEqFxMode::Stereo, gl, gr, -1);
    check (stereo.size() == 35, "Stereo/Main LR: tipo+31 bandas+master+insert sel+insert on = 35");
    check (stereo[0].address == "/fx/1/type" && stereo[0].asInt
               && (int) stereo[0].value == 28, "1º passo: /fx/1/type = 28 (int)");
    check (stereo[1].address == "/fx/1/par/01" && ! stereo[1].asInt, "2º passo: par 01 (float)");
    check (near ((double) stereo[1].value, (double) autoEqGeqDbToOsc01 (-15.0f)),
           "banda 0 clampeada em -15 dB antes da escala OSC");
    check (stereo[stereo.size() - 2].address == "/lr/insert/sel"
               && (int) stereo[stereo.size() - 2].value == 1, "penúltimo: insert sel = slot");
    check (stereo.back().address == "/lr/insert/on" && stereo.back().value == 1.0f,
           "último: insert ON na saída selecionada");

    const auto dual = autoEqBuildFxApplySteps (2, AutoEqFxMode::Dual, gl, gr, 0);
    check (dual.size() == 67, "Dual/Bus 1: tipo+31L+31R+2 masters+insert = 67");
    check ((int) dual[0].value == 27, "Dual: tipo = 27");
    check (dual[32].address == "/fx/2/par/33", "33º passo: primeira banda R = par 33");
    check (dual.back().address == "/bus/1/insert/on" && dual.back().value == 1.0f,
           "Bus 1: insert ON");
    check ((int) dual[dual.size() - 2].value == 3, "Bus: insert sel = Fx2A (3)");

    // ---- Gate de medição Dual: exige L E R ----
    check (autoEqDualMeasurementComplete (true, true), "Dual: L+R medidos → liberado");
    check (! autoEqDualMeasurementComplete (true, false), "Dual: falta R → bloqueado");
    check (! autoEqDualMeasurementComplete (false, true), "Dual: falta L → bloqueado");

    // ---- Restore: snapshot ou flat+off (honesto) ----
    const AutoEqFxSnapshot empty {};
    const auto restoreFlat = autoEqBuildFxRestoreSteps (empty, 1, -1);
    check (restoreFlat.size() == 35, "restore sem snapshot: mesma contagem de passos");

    bool allFlat = true;
    for (size_t i = 1; i + 2 < restoreFlat.size(); ++i)
        if (! near ((double) restoreFlat[i].value, 0.5))
            allFlat = false;
    check (allFlat, "restore sem snapshot: GEQ flat (0.5)");
    check (near ((double) restoreFlat.back().value, 0.0), "restore sem snapshot: insert OFF");

    AutoEqFxSnapshot snap {};
    snap.hasSnapshot = true;
    snap.hasType = true;
    snap.typeValue = 10;
    snap.hasInsert = true;
    snap.insertSel = 3;
    snap.insertOn = true;
    snap.gainsL.fill (-6.0f);

    const auto restoreSnap = autoEqBuildFxRestoreSteps (snap, 1, -1);
    check ((int) restoreSnap[0].value == 10, "restore: tipo do snapshot");
    check (near ((double) restoreSnap[1].value, (double) autoEqGeqDbToOsc01 (-6.0f)),
           "restore: bandas do snapshot");
    check ((int) restoreSnap[restoreSnap.size() - 2].value == 3, "restore: insert sel do snapshot");
    check (near ((double) restoreSnap.back().value, 1.0), "restore: insert volta a ON");

    // ---- Badge honesto: contagem ou endereço exato falho ----
    check (autoEqDeskStatusFxDetail (35, 35, {}).contains ("35/35")
               && autoEqDeskStatusFxDetail (35, 35, {})
                      .contains (juce::String::fromUTF8 ("comandos FX enviados")),
           "badge: contagem de comandos enviados");
    check (autoEqDeskStatusFxDetail (0, 35, { "/fx/1/type" }).contains ("FALHOU")
               && autoEqDeskStatusFxDetail (0, 35, { "/fx/1/type" }).contains ("/fx/1/type"),
           "badge: endereço EXATO que falhou");

    // ---- Regressões textuais: OSC, Main e janela ----
    const auto oscSrc = readRepoSource ("Source/MR18Osc.h");
    check (oscSrc.contains ("sendFxSet"), "MR18Osc: sendFxSet (falso se OSC inativo)");
    check (oscSrc.contains ("requestFxState"), "MR18Osc: requestFxState (readback)");
    check (oscSrc.contains ("getFxValue"), "MR18Osc: getFxValue (cache de readback)");
    check (oscSrc.contains ("fxPending"), "MR18Osc: fila dedicada de readback FX");
    check (oscSrc.contains ("/lr/insert/"), "MR18Osc: readback de /lr/insert");

    const auto mainSrc = readRepoSource ("Source/Main.cpp");
    check (mainSrc.contains ("win->onSendFxStep"), "Main: callback de envio FX");
    check (mainSrc.contains ("win->onRequestFxState"), "Main: callback de readback FX");
    check (mainSrc.contains ("win->onGetFxValue"), "Main: callback de cache FX");
    check (mainSrc.contains ("win->onSetChannelMute"), "Main: mute de canal (isolamento Dual)");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    check (winSrc.contains ("autoEqBuildFxApplySteps"), "janela: plano de aplicação FX");
    check (winSrc.contains ("autoEqBuildFxRestoreSteps"), "janela: plano de restore FX");
    check (winSrc.contains ("applyFxToDesk"), "janela: sequência FX completa");
    check (winSrc.contains ("verifyFxApplyReadback"), "janela: confirmação por readback");
    check (winSrc.contains ("muteUsbSides"), "janela: isolamento USB L/R (Dual)");
    check (winSrc.contains ("onMeasureDual"), "janela: medição Dual");
    check (winSrc.contains (juce::String::fromUTF8 ("Slot FX:")), "Etapa 1: seletor Slot FX");
    check (winSrc.contains ("autoEqFxModeLabel (AutoEqFxMode::Stereo)")
               && winSrc.contains ("autoEqFxModeLabel (AutoEqFxMode::Dual)"),
           "Etapa 1: modo Stereo/Dual Graphic EQ");
    check (winSrc.contains (juce::String::fromUTF8 ("Medir L e R: ")),
           "Etapa 3: botão de medição Dual");
    check (winSrc.contains ("autoEqDeskStatusFxDetail"), "badge: detalhe da sequência FX");
    check (winSrc.contains ("fxCorrR_"), "Etapa 4: coluna de faders R (Dual)");
    check (winSrc.contains ("fxSnapshotTaken_"), "snapshot de Restore por slot");

    const auto s1 = sourceFromTo (winSrc, "void AutoEqWindow::showStage1()",
                                  "void AutoEqWindow::showStage2()");
    check (s1.contains ("fxSlotBox->onChange") && s1.contains ("fxModeBox->onChange"),
           "Etapa 1: combos Slot FX e Modo FX com onChange");

    const auto s3 = sourceFromTo (winSrc, "void AutoEqWindow::showStage3()",
                                  "void AutoEqWindow::showStage3Result()");
    check (s3.contains ("startMeasurementForCurrentMode"),
           "Etapa 3: dispatch Stereo/Dual no clique de medir");

    const auto applyBody = sourceFromTo (winSrc, "void AutoEqWindow::applyCorrectionNow()",
                                         "void AutoEqWindow::onApplyAndClose()");
    check (applyBody.contains ("if (onSendFxStep)"),
           "Aplicar: caminho FX direto quando o callback está ligado");
    check (applyBody.contains ("applyFxToDesk (false)"),
           "Aplicar: dispara a sequência completa no slot FX");
    check (applyBody.indexOf ("panicStopPinkNoise();") < applyBody.indexOf ("onSendFxStep"),
           "Aplicar: panicStop incondicional antes da sequência FX");

    const auto resetBody = sourceFromTo (winSrc, "void AutoEqWindow::onReset()",
                                         "void AutoEqWindow::onReMeasure()");
    check (resetBody.contains ("applyFxToDesk (true)"),
           "Zerar: restaura a mesa (snapshot FX ou flat+off)");

    const auto closeBody = sourceFromTo (winSrc, "void AutoEqWindow::onApplyAndClose()",
                                         "void AutoEqWindow::updateDeskStatusUi()");
    check (closeBody.contains ("applyFxToDesk (true)"),
           "Aplicar e fechar sem Manter correção: restaura a mesa");
}

// ============================================================================
// Teste 25: GEQ NATIVO das saídas (Main LR + Bus 1–6) — destino principal do
// AutoEQ. Endereços confirmados por sonda em hardware (MR18V2 fw 1.26):
// {out}/eq/{on,mode}, {out}/geq/{banda} (0..1 = -15..+15 dB, passo 0,5 dB),
// {out}/insert/on. Cobre prefixos, 31 sufixos, conversão quantizada,
// snapshot, planos aplicar/flat/restaurar, detalhe de verificação e bloqueio
// de X32/M32.
// ============================================================================
static void testNativeOutputGeq()
{
    // ---- Prefixo da saída ----
    check (autoEqOutputPrefix (-1) == "/lr", "prefixo Main LR = /lr");
    check (autoEqOutputPrefix (0) == "/bus/1", "prefixo Bus 1 = /bus/1");
    check (autoEqOutputPrefix (5) == "/bus/6", "prefixo Bus 6 = /bus/6");
    check (autoEqOutputPrefix (7) == "/bus/6", "prefixo clampera Bus 6");
    check (autoEqOutputPrefix (-2) == "/lr", "prefixo negativo = /lr");

    // ---- 31 sufixos nativos (convenção X-Air, SEM ponto em 1k25 etc.) ----
    static const char* const kExpected[31] = {
        "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160",
        "200", "250", "315", "400", "500", "630", "800", "1k", "1k25", "1k6",
        "2k", "2k5", "3k15", "4k", "5k", "6k3", "8k", "10k", "12k5", "16k",
        "20k"
    };

    bool suffixesOk = true;
    for (int b = 0; b < 31; ++b)
        if (autoEqNativeGeqBandSuffix (b) != juce::String (kExpected[b]))
            suffixesOk = false;
    check (suffixesOk, "31 sufixos nativos exatos (ordem de kGeqFreqs)");
    check (autoEqNativeGeqBandSuffix (17) == "1k" && autoEqNativeGeqBandSuffix (18) == "1k25",
           "sufixos 1k/1k25 (sem ponto)");
    check (autoEqNativeGeqBandSuffix (30) == "20k", "sufixo 20k");
    check (autoEqNativeGeqBandSuffix (-1).isEmpty() && autoEqNativeGeqBandSuffix (31).isEmpty(),
           "sufixo fora de faixa = vazio");
    // Diferencia da label de UI (que usa 1.25k/1.6k/2.5k/3.15k/6.3k/12.5k).
    check (autoEqNativeGeqBandSuffix (18) != autoEqFormatBandLabel (18),
           "sufixo nativo difere do rótulo de UI (1k25 != 1.25k)");

    // ---- Endereços ----
    check (autoEqNativeGeqAddress (-1, 0) == "/lr/geq/20", "geq Main LR banda 0");
    check (autoEqNativeGeqAddress (-1, 17) == "/lr/geq/1k", "geq Main LR 1k (sonda confirmou)");
    check (autoEqNativeGeqAddress (2, 30) == "/bus/3/geq/20k", "geq Bus 3 banda 30");
    check (autoEqNativeEqOnAddress (-1) == "/lr/eq/on", "eq/on Main LR");
    check (autoEqNativeEqModeAddress (0) == "/bus/1/eq/mode", "eq/mode Bus 1");
    check (autoEqNativeInsertOnAddress (5) == "/bus/6/insert/on", "insert/on Bus 6");

    // ---- Conversão quantizada (passo 0,5 dB; flat 0.5) ----
    check (near ((double) autoEqNativeGeqDbToOsc01 (-15.0f), 0.0), "-15 dB → 0.0");
    check (near ((double) autoEqNativeGeqDbToOsc01 (0.0f), 0.5), "0 dB → 0.5 (flat)");
    check (near ((double) autoEqNativeGeqDbToOsc01 (15.0f), 1.0), "+15 dB → 1.0");
    check (near ((double) autoEqNativeGeqDbToOsc01 (3.0f), 0.6, 1e-4), "+3 dB → 0.6");
    check (near ((double) autoEqNativeGeqDbToOsc01 (-20.0f), 0.0), "abaixo de -15 clampeia");
    check (near ((double) autoEqNativeGeqDbToOsc01 (20.0f), 1.0), "acima de +15 clampeia");
    // Quantização: 0.3 dB → round(15.3*2)/60 = 31/60.
    check (near ((double) autoEqNativeGeqDbToOsc01 (0.3f), 31.0 / 60.0, 1e-4),
           "0.3 dB quantiza para 31/60 (grade 0,5 dB)");
    check (near ((double) autoEqNativeGeqOsc01ToDb (0.5f), 0.0), "0.5 → 0 dB");
    check (near ((double) autoEqNativeGeqOsc01ToDb (1.0f), 15.0), "1.0 → +15 dB");
    check (near ((double) autoEqNativeGeqOsc01ToDb (0.0f), -15.0), "0.0 → -15 dB");
    // Round-trip dentro da tolerância de 0,25 dB.
    bool rtOk = true;
    for (float db : { -15.0f, -7.3f, -0.4f, 0.0f, 1.2f, 3.0f, 14.8f, 15.0f })
    {
        const float back = autoEqNativeGeqOsc01ToDb (autoEqNativeGeqDbToOsc01 (db));
        if (std::abs (back - db) > 0.26f)
            rtOk = false;
    }
    check (rtOk, "round-trip dB→osc01→dB dentro de 0,25 dB");

    // ---- eq/mode ----
    check (autoEqNativeModeValueFor (AutoEqMode::GEQ) == 1, "GEQ → 1");
    check (autoEqNativeModeValueFor (AutoEqMode::TEQ) == 2, "TEQ → 2");
    check (autoEqNativeModeValueFor (AutoEqMode::PEQ) == 1, "PEQ → 1 (fallback GEQ)");

    // ---- Plano de APLICAR (34 passos: 31 bandas + mode + on) ----
    std::array<float, 31> gains {};
    gains.fill (0.0f);
    gains[0] = 20.0f;    // clamp → +15 (teto nativo)
    gains[1] = -20.0f;   // clamp → -15
    gains[17] = -6.0f;

    const auto apply = autoEqBuildNativeApplySteps (-1, AutoEqMode::GEQ, gains);
    check (apply.size() == 33, "aplicar: 33 passos");
    check (apply[0].address == "/lr/geq/20" && ! apply[0].asInt, "1º = banda 0 (float)");
    check (near ((double) apply[0].value, 1.0, 1e-4), "banda 0 clampeada +15 (nativo) → 1.0");
    check (near ((double) apply[1].value, 0.0), "banda 1 clampeada -15 → 0.0");
    check (apply[31].address == "/lr/eq/mode" && apply[31].asInt
               && (int) apply[31].value == 1, "32º = eq/mode = GEQ (int)");
    check (apply[32].address == "/lr/eq/on" && apply[32].asInt && apply[32].value == 1.0f,
           "33º = eq/on = 1");
    

    const auto applyTeq = autoEqBuildNativeApplySteps (3, AutoEqMode::TEQ, gains);
    check (applyTeq[31].address == "/bus/4/eq/mode" && (int) applyTeq[31].value == 2,
           "aplicar TEQ no Bus 4 → eq/mode = 2");

    // ---- Plano FLAT (zerar para medir) ----
    const auto flat = autoEqBuildNativeFlatSteps (-1);
    check (flat.size() == 33, "flat: 33 passos");
    bool allFlat = true;
    for (int i = 0; i < 31; ++i)
        if (! near ((double) flat[i].value, 0.5))
            allFlat = false;
    check (allFlat, "flat: 31 bandas em 0.5");
    check (flat[31].address == "/lr/eq/mode" && (int) flat[31].value == 1, "flat: mode = GEQ");
    check (flat[32].address == "/lr/eq/on" && flat[32].value == 1.0f, "flat: on = 1");

    // ---- Plano de RESTAURAR (usa busIndex/gains/mode/on do snapshot) ----
    AutoEqNativeSnapshot snap;
    snap.busIndex = 2;             // Bus 3
    snap.eqOn = 0;
    snap.eqMode = kAutoEqNativeModePeq;   // restaura PEQ original
    snap.gains.fill (0.42f);
    snap.readCount = 33;
    snap.complete = true;

    const auto restore = autoEqBuildNativeRestoreSteps (snap);
    check (restore.size() == 33, "restaurar: 33 passos");
    check (restore[0].address == "/bus/3/geq/20", "restaurar usa busIndex do snapshot");
    check (near ((double) restore[0].value, 0.42), "restaurar usa osc01 do snapshot");
    check (restore[31].address == "/bus/3/eq/mode" && (int) restore[31].value == 0,
           "restaurar eq/mode original (PEQ=0)");
    check (restore[32].address == "/bus/3/eq/on" && restore[32].value == 0.0f,
           "restaurar eq/on original (0)");

    // ---- Snapshot: completude + serialização ----
    AutoEqNativeSnapshot s2;
    check (! s2.isComplete(), "snapshot vazio incompleto");
    s2.readCount = 32;
    check (! s2.isComplete(), "32/33 incompleto");
    s2.readCount = 33;
    s2.complete = true;
    check (s2.isComplete(), "33/33 completo");

    s2.busIndex = -1;
    s2.eqOn = 1;
    s2.eqMode = 2;
    s2.gains[5] = 0.61f;
    s2.hasInsert = true;
    s2.insertOn = true;

    const auto text = autoEqNativeSnapshotToString (s2);
    const auto back = autoEqNativeSnapshotFromString (text);
    check (back.busIndex == -1 && back.eqOn == 1 && back.eqMode == 2, "snapshot round-trip (cabeçalho)");
    check (near ((double) back.gains[5], 0.61, 1e-4), "snapshot round-trip (banda 5)");
    check (back.hasInsert && back.insertOn, "snapshot round-trip (insert)");
    check (back.isComplete(), "snapshot round-trip (completo)");

    // ---- Detalhe honesto de verificação ----
    check (autoEqNativeVerifyDetail (33, 33, {})
               .contains (juce::String::fromUTF8 ("confirmadas")),
           "verificação: 33/33 confirmadas");
    check (autoEqNativeVerifyDetail (30, 33, { "/lr/geq/1k" })
               .contains ("/lr/geq/1k")
               && autoEqNativeVerifyDetail (30, 33, { "/lr/geq/1k" })
                      .contains (juce::String::fromUTF8 ("DIVERGENTE")),
           "verificação: lista endereço divergente exato");

    // ---- Bloqueio de X32/M32 ----
    check (autoEqNativeAllowedModel ("MR18V2"), "MR18V2 permitido");
    check (autoEqNativeAllowedModel ("XR18"), "XR18 permitido");
    check (autoEqNativeAllowedModel ("MR18-Cajaba"), "nome com MR18 permitido");
    check (! autoEqNativeAllowedModel ("X32"), "X32 BLOQUEADO");
    check (! autoEqNativeAllowedModel ("M32"), "M32 BLOQUEADO");
    check (! autoEqNativeAllowedModel ("XL32"), "XL32 BLOQUEADO");
    check (! autoEqNativeAllowedModel ("x32"), "x32 minúsculo BLOQUEADO");

    // ---- Destino ----
    check (autoEqDestinationLabel (AutoEqDestination::NativeGEQ)
               == juce::String::fromUTF8 ("GEQ da saída"), "rótulo destino nativo");
    check (autoEqDestinationLabel (AutoEqDestination::SlotFX) == juce::String::fromUTF8 ("Slot FX"),
           "rótulo destino Slot FX");

    // ---- Regressão: faixa NATIVA COMPLETA -15/+15 no plano de aplicar (o
    // GEQ nativo aceita -15..+15; NÃO há trava artificial em +3 — o reforço
    // padrão é +15 dB antes de quantizar). ----
    std::array<float, 31> huge {};
    huge.fill (99.0f);
    const auto applyHuge = autoEqBuildNativeApplySteps (-1, AutoEqMode::GEQ, huge);
    check (near ((double) applyHuge[0].value, 1.0, 1e-4),
           "ganho absurdo clampeia no reforço nativo +15 dB → 1.0");
    std::array<float, 31> low {};
    low.fill (-99.0f);
    const auto applyLow = autoEqBuildNativeApplySteps (-1, AutoEqMode::GEQ, low);
    check (near ((double) applyLow[0].value, 0.0),
           "ganho absurdo clampeia no corte máx. -15 dB → 0.0");
}

// ============================================================================
// Teste 26: GEQ NATIVO — wiring da janela + Main + OSC + AppSettings (destino
// primário). Regressões de fonte: sendEqSet/requestOutputEqState/getOutputEqValue
// com fila de reenvio, modelo do /xinfo (bloqueio X32/M32), sequência nativa
// (snapshot→insert→flat→ruído), aplicação em lotes + verificação 0,25 dB +
// reenvio, restore seguro, A/B na mesa, persistência AppSettings (pós-queda) e
// Voltar/fechar restaurando antes de aplicar.
// ============================================================================
static void testNativeGeqWiring()
{
    const auto oscSrc = readRepoSource ("Source/MR18Osc.h");
    check (oscSrc.contains ("bool sendEqSet"), "MR18Osc: sendEqSet (escrita EQ nativo)");
    check (oscSrc.contains ("void requestOutputEqState"), "MR18Osc: requestOutputEqState (readback)");
    check (oscSrc.contains ("bool getOutputEqValue"), "MR18Osc: getOutputEqValue (readback cache)");
    check (oscSrc.contains ("outputEqPending") && oscSrc.contains ("kOutputEqMaxRetries"),
           "MR18Osc: fila de readback COM REENVIO (tolerância a perda UDP)");
    check (oscSrc.contains ("isOutputEqAddress"), "MR18Osc: matcher de endereço EQ nativo");
    check (oscSrc.contains ("outputEqValues.erase"),
           "MR18Osc: limpa cache antes do readback (valor velho nunca confirma)");
    check (oscSrc.contains ("consoleModel"), "MR18Osc: modelo do /xinfo (bloqueia X32/M32)");
    check (oscSrc.indexOf ("isOutputEqAddress (address)") < oscSrc.indexOf ("Bus real:"),
           "MR18Osc: EQ nativo parseado ANTES do ramo genérico /bus/ (não engole PEQ/mix)");

    const auto mainSrc = readRepoSource ("Source/Main.cpp");
    check (mainSrc.contains ("win->onSendEqSet = ") && mainSrc.contains ("win->onRequestOutputEqState = ")
               && mainSrc.contains ("win->onGetOutputEqValue = "),
           "Main: callbacks EQ nativo ligados");
    check (mainSrc.contains ("win->onGetConsoleModel = "), "Main: expõe modelo da mesa");
    check (mainSrc.contains ("win->onPersistNativeSnapshot = ") && mainSrc.contains ("win->onClearNativeSnapshot = "),
           "Main: persistência do snapshot nativo (AppSettings)");
    check (mainSrc.contains ("offerRecoverNativeSnapshot"), "Main: recuperação pós-queda");
    check (mainSrc.contains ("autoEqNativeSnapshot"), "Main: usa settings.autoEqNativeSnapshot");

    const auto setSrc = readRepoSource ("Source/AppSettings.h");
    check (setSrc.contains ("autoEqNativeSnapshot"), "AppSettings: campo do snapshot");
    check (setSrc.contains ("\"autoEqNativeSnapshot\""), "AppSettings: snapshot no load/save");

    const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
    check (winSrc.contains ("destBox") && winSrc.contains ("autoEqDestinationLabel"),
           "Janela: seletor de destino (GEQ da saída / Slot FX)");
    check (winSrc.contains ("nativeDestinationAllowed()") && winSrc.contains ("setItemEnabled (1, false)"),
           "Janela: X32/M32 bloqueia o destino nativo");
    check (winSrc.contains ("Dual (L e R separados) indisponível no destino nativo"),
           "Janela: explica que Dual é indisponível no nativo");
    check (winSrc.contains ("startNativeMeasureFlow()") && winSrc.contains ("advanceNativeFlow()"),
           "Janela: máquina de estados da medição nativa");
    check (winSrc.contains ("NativeFlow::Snapshot") && winSrc.contains ("NativeFlow::FlatZero"),
           "Janela: estados snapshot + zerar-para-flat");
    check (winSrc.contains ("nativeFlatConfirmed()"),
           "Janela: confirma flat por readback antes do ruído");
    check (winSrc.contains ("Desligar insert e medir"),
           "Janela: aviso de insert ativo (não desliga sem confirmação)");
    check (winSrc.contains ("applyNativeToDesk()") && winSrc.contains ("verifyNativeApply()"),
           "Janela: aplicar + verificar GEQ nativo");
    check (winSrc.contains ("nativeResendRoundsLeft_") && winSrc.contains ("0.25f"),
           "Janela: reenvio das divergentes (≤2x) tolerância 0,25 dB");
    check (winSrc.contains ("autoEqNativeVerifyDetail"),
           "Janela: badge honesto com endereços exatos");
    check (winSrc.contains ("restoreNativeToDesk()") && winSrc.contains ("maybeRestoreOnNavigate()"),
           "Janela: restore seguro (snapshot) + Voltar/troca de saída");

    const auto safeBody = sourceFromTo (winSrc, "void AutoEqWindow::safeShutdown()",
                                        "void AutoEqWindow::resized()");
    check (safeBody.contains ("restoreNativeToDesk()"),
           "Janela: fechar/Quit restaura GEQ nativo (se não mantém correção)");

    const auto s3dispatch = sourceFromTo (winSrc, "void AutoEqWindow::startMeasurementForCurrentMode",
                                          "void AutoEqWindow::onMeasureDual");
    check (s3dispatch.contains ("AutoEqDestination::NativeGEQ") && s3dispatch.contains ("startNativeMeasureFlow"),
           "Janela: medir no nativo usa a sequência (sem diálogo 'Já mudei — Medir')");

    const auto winHdr = readRepoSource ("Source/AutoEqWindow.h");
    check (winHdr.contains ("onSendEqSet") && winHdr.contains ("onRequestOutputEqState")
               && winHdr.contains ("NativeFlow"),
           "Janela.h: callbacks nativos + estado da sequência");

    // ---- Ciclo "faixa nativa completa": seletor Reforço máx. REMOVIDO ----
    check (! winSrc.contains ("Reforço máx") && ! winSrc.contains ("boostBox")
               && ! winSrc.contains ("boostLabel"),
           "Janela: seletor 'Reforço máx.' removido (sem combo/estado/callback)");

    const auto s4 = sourceFromTo (winSrc, "void AutoEqWindow::showStage4()",
                                  "void AutoEqWindow::onSelectOutput");
    check (s4.contains ("setRange (-15.0, boostMax, 0.5)"),
           "Etapa 4: faders na faixa nativa -15..+15 (sem trava +3)");
    check (s4.contains ("faixa nativa -15 dB a +") && ! s4.contains ("+3 dB fixo")
               && ! s4.contains ("reforço máx."),
           "Etapa 4: textos citam a faixa nativa (nunca '+3 dB fixo')");

    // ---- Voltar em POSIÇÃO FIXA (20, H-56) nas etapas 2/3/3-result/4 ----
    check (countOccurrences (winSrc, "addBackButton (panel, 20, H - 56, 110, 36") >= 3,
           "Janela: Voltar em (20, H-56) nas Etapas 2/3/4 (posição idêntica)");
    const auto s3r = sourceFromTo (winSrc, "void AutoEqWindow::showStage3Result()",
                                   "void AutoEqWindow::showStage4()");
    check (s3r.contains ("btnY = H - 56") && s3r.contains ("addBackButton (panel, 20, btnY"),
           "Janela: Etapa 3-result Voltar em (20, H-56)");

    // ---- Restore seguro em ERRO/cancelamento (abortNativeFlow) ----
    const auto abortBody = sourceFromTo (winSrc, "void AutoEqWindow::abortNativeFlow",
                                         "void AutoEqWindow::startNativeMeasureFlow");
    check (abortBody.contains ("restoreNativeToDesk()"),
           "Janela: abortNativeFlow RESTAURA o snapshot se a mesa foi alterada");

    const auto flowBody = sourceFromTo (winSrc, "void AutoEqWindow::advanceNativeFlow",
                                        "bool AutoEqWindow::nativeFlatConfirmed");
    check (countOccurrences (flowBody, "nativeDeskModified_ = true") >= 3,
           "Janela: mesa marcada como modificada JÁ no envio do flat (timeout restaura)");

    const auto startBody = sourceFromTo (winSrc, "void AutoEqWindow::startNativeMeasureFlow",
                                         "void AutoEqWindow::advanceNativeFlow");
    check (startBody.contains ("restoreNativeToDesk()"),
           "Janela: novo fluxo RESTAURA antes de fotografar mesa já alterada");

    const auto restoreBody = sourceFromTo (winSrc, "void AutoEqWindow::restoreNativeToDesk()",
                                           "void AutoEqWindow::updateNativeBadge()");
    check (restoreBody.contains ("nativeFlow_ = NativeFlow::Idle"),
           "Janela: restore devolve o fluxo a Idle (nunca mede sobre desk restaurado)");
}

// ============================================================================
// Teste 27: correções da bancada (2026-12-28) —
//  (1) sinal da correção: correctionDb = targetDb - measuredDb (pico -> corte,
//      vale -> reforço limitado a +3 dB), Antes = desvio medido, Depois = Antes
//      + Correção (residual ~ 0 quando não clampado);
//  (2) padrões da Etapa 1: HPF = 20 Hz e LPF = 20000 Hz (construtor + reset);
//  (3) VU meter oscila já na Etapa 1 (onFetchRtaSamples usa o canal VIVO da
//      janela, não o autoEqRtaChannel defasado);
//  (4) ruído rosa no PRIMEIRO clique (botão da Etapa 2 chama startPinkNoise
//      direto; a preparação nativa gateia a MEDIÇÃO, não o ruído).
// ============================================================================
static void testBenchCorrections()
{
    // ---- (1) Sinal da correção: correctionDb = targetDb - measuredDb ----
    // Faixa nativa COMPLETA: reforço padrão +15 dB (sem trava artificial em +3).
    std::array<float, 31> sent {}, captured {};
    sent.fill (-20.0f);       // referência plana -> targetShape ~ 0
    captured.fill (-20.0f);
    captured[10] = -14.0f;    // pico (+6 dB relativo) -> deve CORTAR
    captured[20] = -26.0f;    // vale (-6 dB relativo) -> deve REFORÇAR (+6, dentro da faixa)
    captured[5]  = -60.0f;    // vale profundo -> satura em +15 dB (teto nativo)
    captured[25] = 20.0f;     // pico grande -> satura em -15 dB

    const auto c = autoEqComputeCorrection (sent, captured);

    // Banda 10 (pico): capturedShape=+6, deviation=+6, correction=-6 (corte).
    check (c.correctionDb[10] < -5.0f && c.correctionDb[10] > -7.0f,
           "pico -> correção é CORTE (negativo), ~ -6 dB");
    check (near (c.beforeErrorDb[10], 6.0, 0.5),
           "Antes = desvio MEDIDO (pico é POSITIVO - curva captada, não a correção)");
    check (near (c.correctionDb[10], -6.0, 0.5),
           "correctionDb = targetDb - measuredDb (banda 10: 0 - 6 = -6)");
    check (near (c.afterErrorDb[10], c.beforeErrorDb[10] + c.correctionDb[10], 0.01),
           "Depois = Antes + Correção (banda 10)");
    check (std::abs (c.afterErrorDb[10]) < 0.5f,
           "Depois (banda 10, sem clamp) ~ 0 (residual plano)");

    // Banda 20 (vale): deviation=-6 -> reforço +6 (DENTRO da faixa nativa, sem clamp).
    check (near (c.correctionDb[20], 6.0, 0.01),
           "vale -> REFORÇO +6 dB (faixa nativa completa, sem trava +3)");
    check (near (c.afterErrorDb[20], c.beforeErrorDb[20] + c.correctionDb[20], 0.01),
           "Depois = Antes + Correção (banda 20)");
    check (std::abs (c.afterErrorDb[20]) < 0.5f,
           "vale dentro da faixa -> residual ~ 0 (corrigido por completo)");

    // Clamps de pico/vale profundos (faixa nativa -15/+15).
    check (near (c.correctionDb[5], 15.0, 0.01), "vale profundo satura em +15 dB (teto nativo)");
    check (near (c.correctionDb[25], -15.0, 0.01), "pico grande satura em -15 dB");

    // Banda plana: correção/Antes/Depois ~ 0.
    check (std::abs (c.correctionDb[0]) < 0.5f && std::abs (c.beforeErrorDb[0]) < 0.5f
               && std::abs (c.afterErrorDb[0]) < 0.5f,
           "banda plana -> correção/Antes/Depois ~ 0");

    // ---- (2) Padrões da Etapa 1: HPF = 20 Hz, LPF = 20000 Hz ----
    {
        AutoEqModel m;
        check (near (m.output (0).hpfFreq, 20.0), "Main LR: HPF padrão = 20 Hz");
        check (near (m.output (0).lpfFreq, 20000.0), "Main LR: LPF padrão = 20000 Hz");
        check (near (m.output (3).hpfFreq, 20.0), "Bus: HPF padrão = 20 Hz");
        check (near (m.output (3).lpfFreq, 20000.0), "Bus: LPF padrão = 20000 Hz");
        check (! m.output (0).hpfOn && ! m.output (0).lpfOn,
               "HPF/LPF desligados por padrão (Full Range)");

        m.outputRef (2).hpfFreq = 999.0;
        m.outputRef (2).lpfFreq = 111.0;
        m.reset();
        check (near (m.output (2).hpfFreq, 20.0), "reset: HPF volta a 20 Hz");
        check (near (m.output (2).lpfFreq, 20000.0), "reset: LPF volta a 20000 Hz");
    }

    // ---- (3) VU meter na Etapa 1: onFetchRtaSamples usa o canal VIVO ----
    {
        const auto mainSrc = readRepoSource ("Source/Main.cpp");
        const auto fetch = sourceFromTo (mainSrc, "win->onFetchRtaSamples",
                                         "win->onFetchReferenceSamples");
        check (fetch.contains ("getRtaChannel()"),
               "Main: onFetchRtaSamples lê o canal atual da janela (VU já na Etapa 1)");
        check (fetch.contains ("AutoEqWindow::getExistingInstance()"),
               "Main: obtém a janela viva dentro de onFetchRtaSamples");
    }

    // ---- (4) Ruído rosa no primeiro clique (Etapa 2 -> startPinkNoise) ----
    {
        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto s2 = sourceFromTo (winSrc, "void AutoEqWindow::showStage2()",
                                      "void AutoEqWindow::showStage3()");
        check (s2.contains ("noiseBtn->onClick") && s2.contains ("startPinkNoise();"),
               "Etapa 2: toggle 'Pink noise' chama startPinkNoise direto (1º clique)");
        check (! s2.contains ("startNativeMeasureFlow"),
               "Etapa 2: botão de ruído NÃO gateia com a sequência nativa");

        // A preparação nativa (snapshot->flat->readback) continua gateando a
        // MEDIÇÃO (dispatch da Etapa 3), não o ruído.
        const auto s3 = sourceFromTo (winSrc, "void AutoEqWindow::startMeasurementForCurrentMode",
                                      "void AutoEqWindow::onMeasureDual");
        check (s3.contains ("startNativeMeasureFlow") && s3.contains ("NativeFlow::Ready"),
               "Etapa 3: medição nativa roda snapshot->insert->flat->confirmar");
    }

    // ---- (5) Faixa NATIVA COMPLETA -15/+15: padrão +15 (sem trava em +3);
    // o parâmetro maxBoostDb permanece como API (limite menor continua válido). ----
    {
        // Vale profundo (desvio ~ -40) → pede reforço grande, clampado ao teto.
        std::array<float, 31> s2 {}, c2 {};
        s2.fill (-20.0f);
        c2.fill (-20.0f);
        c2[10] = -60.0f;

        // Padrão (+15 dB = faixa nativa): clampa no teto físico OSC.
        const auto cDefault = autoEqComputeCorrection (s2, c2);
        check (near (cDefault.correctionDb[10], 15.0, 0.01),
               "padrão (faixa nativa +15 dB): vale profundo clampado em +15 dB");
        check (near (kAutoEqMaxBoostDb, 15.0), "kAutoEqMaxBoostDb = +15 dB (sem trava artificial em +3)");
        check (near (kAutoEqBoostDefaultDb, 15.0), "kAutoEqBoostDefaultDb = +15 dB (teto físico OSC)");

        // Limite explícito +15: idêntico ao padrão (faixa nativa).
        const auto cMax = autoEqComputeCorrection (s2, c2, 15.0f);
        check (near (cMax.correctionDb[10], 15.0, 0.01),
               "limite +15 dB explícito: vale atinge +15 dB (teto físico OSC)");

        // Intermediário (+6 dB): a API de limite menor continua válida.
        const auto c6 = autoEqComputeCorrection (s2, c2, 6.0f);
        check (near (c6.correctionDb[10], 6.0, 0.01), "limite menor (+6 dB) ainda clampeia em +6");

        // Corte PERMANECE fixo em -15 dB independentemente do limite de reforço.
        std::array<float, 31> cPeak {};
        cPeak.fill (-20.0f);
        cPeak[10] = 40.0f;   // pico grande → corte
        const auto cPeakMax = autoEqComputeCorrection (s2, cPeak, 15.0f);
        check (near (cPeakMax.correctionDb[10], -15.0, 0.01),
               "corte fixo em -15 dB mesmo com limite de reforço +15 dB");

        // Plano de aplicação nativo: ganho absurdo clampeia ao limite ativo → osc01.
        std::array<float, 31> huge {};
        huge.fill (99.0f);
        const auto applyDef = autoEqBuildNativeApplySteps (-1, AutoEqMode::GEQ, huge);        // padrão +15
        const auto apply6 = autoEqBuildNativeApplySteps (-1, AutoEqMode::GEQ, huge, 6.0f);    // +6
        check (near ((double) applyDef[0].value, 1.0, 1e-4),
               "plano aplicar padrão (+15): 99 dB → 1.0 osc01 = round((15+15)*2)/60");
        check (near ((double) apply6[0].value, 0.7, 1e-4),
               "plano aplicar +6: 99 dB → 0.7 osc01 = round((6+15)*2)/60");

        // Conversão osc01 (explícita): -15→0, 0→0.5, +3→0.6, +15→1, quantização 0,5 dB.
        check (near ((double) autoEqNativeGeqDbToOsc01 (-15.0f), 0.0), "osc01: -15 dB → 0.0");
        check (near ((double) autoEqNativeGeqDbToOsc01 (0.0f), 0.5), "osc01: 0 dB → 0.5 (flat)");
        check (near ((double) autoEqNativeGeqDbToOsc01 (3.0f), 0.6, 1e-4), "osc01: +3 dB → 0.6");
        check (near ((double) autoEqNativeGeqDbToOsc01 (15.0f), 1.0), "osc01: +15 dB → 1.0");
        check (near ((double) autoEqNativeGeqDbToOsc01 (0.3f), 31.0 / 60.0, 1e-4),
               "osc01: 0.3 dB quantiza na grade 0,5 dB (31/60)");
        check (near ((double) autoEqNativeGeqOsc01ToDb (1.0f), 15.0), "osc01→dB: 1.0 → +15 dB");

        // Setter do modelo: clampeia a [0, +15]; padrão = faixa nativa (+15).
        AutoEqModel m;
        check (near ((double) m.maxBoostDb(), 15.0), "modelo: limite de reforço padrão = +15 dB (nativo)");
        m.setMaxBoostDb (6.0f);
        check (near ((double) m.maxBoostDb(), 6.0), "setMaxBoostDb(6) → +6 dB (API mantém limites menores)");
        m.setMaxBoostDb (99.0f);
        check (near ((double) m.maxBoostDb(), 15.0), "setMaxBoostDb(99) clampeia em +15 (teto OSC)");
        m.setMaxBoostDb (-5.0f);
        check (near ((double) m.maxBoostDb(), 0.0), "setMaxBoostDb(-5) clampeia em 0");
        m.setMaxBoostDb (15.0f);
        check (near ((double) m.maxBoostDb(), 15.0), "setMaxBoostDb(15) → +15 dB");

        // reset() NÃO altera o limite (mantido como o modo); modelo novo = +15 nativo.
        m.setMaxBoostDb (6.0f);
        m.reset();
        check (near ((double) m.maxBoostDb(), 6.0), "reset() mantém o limite de reforço");
        AutoEqModel m2;
        check (near ((double) m2.maxBoostDb(), 15.0), "modelo novo = +15 dB (faixa nativa completa)");
    }

    // ---- (6) Etapa 2: botão ÚNICO toggle "Pink noise", Auto-Gain renomeado e
    // SEMPRE visível, "Parar ruído"/"Parar / Cancelar" removidos + fallback de
    // clip → atenuação gradual do nível do ruído rosa. ----
    {
        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto s2 = sourceFromTo (winSrc, "void AutoEqWindow::showStage2()",
                                      "void AutoEqWindow::showStage3()");
        check (s2.contains ("new juce::TextButton (juce::String::fromUTF8 (\"Pink noise\"))")
                       && s2.contains ("setClickingTogglesState (true)")
                       && s2.contains ("buttonOnColourId") && s2.contains ("textColourOnId"),
               "Etapa 2: toggle ÚNICO 'Pink noise' = TextButton estilo Auto-Gain (sem caixa de seleção)");
        check (s2.contains ("refreshPinkNoiseToggle()"),
               "Etapa 2: toggle sincronizado com o lifecycle (destaque de ativo)");
        check (! s2.contains ("fromUTF8 (\"Parar ruído\")")
                       && ! s2.contains ("fromUTF8 (\"Ligar ruído rosa\")")
                       && ! s2.contains ("fromUTF8 (\"Parar / Cancelar\")"),
               "Etapa 2: 'Parar ruído'/'Ligar ruído rosa'/'Parar / Cancelar' REMOVIDOS");
        check (s2.contains ("fromUTF8 (\"Auto-Gain\")") && ! s2.contains ("(~5 s)"),
               "Etapa 2: botão renomeado 'Auto-Gain' (sem sufixo '~5 s')");

        const auto agStart = sourceFromTo (winSrc, "void AutoEqWindow::onAutoGain()",
                                           "void AutoEqWindow::startMeasurementForCurrentMode");
        check (agStart.contains ("setAutoGainButtonRunning (true)")
                       && winSrc.contains ("MixerTheme::amber"),
               "Etapa 2: Auto-Gain PERMANECE visível em andamento (estado âmbar)");

        // Fallback de clip: atenuação gradual do NÍVEL DO RUÍDO ROSA (pura).
        check (near ((double) kAutoEqClipFallbackFloor, 0.05)
                       && near ((double) kAutoEqClipFallbackFactor, 0.75)
                       && near (kAutoEqClipFallbackIntervalMs, 250.0),
               "fallback clip: piso seguro 0,05 / fator 0,75 / debounce 250 ms");
        check (near ((double) autoEqClipFallbackNextLevel (0.25f), 0.1875, 1e-4),
               "fallback clip: 0,25 → 0,1875 (×0,75)");
        check (near ((double) autoEqClipFallbackNextLevel (0.06f), 0.05, 1e-4),
               "fallback clip: 0,06 → 0,05 (respeita o piso seguro)");
        check (near ((double) autoEqClipFallbackNextLevel (0.01f), 0.05, 1e-4),
               "fallback clip: abaixo do piso → piso (nunca abaixo)");

        const auto fb = sourceFromTo (winSrc, "void AutoEqWindow::updateClipFallback()",
                                      "void AutoEqWindow::setAutoGainButtonRunning");
        check (fb.isNotEmpty() && fb.contains ("autoEqClipFallbackNextLevel")
                       && fb.contains ("setLevel") && fb.contains ("manualNoiseLevel_"),
               "fallback de clip: atenua o nível do ruído (setLevel atômico + setpoint manual)");
        check (fb.contains ("Clip cessado") && fb.contains ("CLIP RESIDUAL"),
               "fallback: convergência só sem clip; residual explícito no piso");
        check (fb.contains ("Sobrecarga/CLIP no Input") && fb.contains ("MixerTheme::amber"),
               "fallback: aviso claro de sobrecarga (label âmbar)");

        // Latch de clip com AUTO-LIMPEZA: ~1,5 s sem clip limpam "Clip: SIM"
        // (antes persistia para sempre após o 1º evento e invalidava a leitura).
        AutoEqModel mClip;
        PinkNoiseGenerator nClip;
        AutoEqEngine eClip (mClip, nClip);
        float loudClip[256];

        for (int i = 0; i < 256; ++i)
            loudClip[(size_t) i] = (i % 2 == 0) ? 1.0f : -1.0f;

        eClip.analyzeBlock (loudClip, 256, 48000.0);
        check (eClip.clipped (), "clip: latcha no bloco com pico ≥ 0,99");

        float quietClip[256] {};   // silêncio

        for (int i = 0; i < 100; ++i)   // 100×256 = 25600 amostras (~0,53 s)
            eClip.analyzeBlock (quietClip, 256, 48000.0);

        check (eClip.clipped (), "clip: latch AGUENTA antes de ~1,5 s sem clip");

        for (int i = 0; i < 250; ++i)   // total 350×256 = 89600 ≥ 72000 amostras
            eClip.analyzeBlock (quietClip, 256, 48000.0);

        check (! eClip.clipped (), "clip: AUTO-LIMPEZA após ~1,5 s sem clip (72000 amostras @48k)");

        // "Medir →" só sem clip (convergência real): gate no updateMeters.
        const auto meters = sourceFromTo (winSrc, "void AutoEqWindow::updateMeters()",
                                          "//==============================================================================\n// Etapa 1:");
        check (meters.contains ("! engine_.clipped ()"),
               "Etapa 2: 'Medir →' bloqueado com clip ativo (pronto só sem clip)");
    }

    // ---- (7) Input padrão Off + gate de saída no Pink noise + estados
    // Pink noise/48V + bloqueio/liberação da janela principal por etapa. ----
    {
        // Gate puro: Main LR sempre conta; Bus precisa estar ATIVO (enabled);
        // seleção inválida bloqueia.
        AutoEqModel gm;
        check (autoEqPinkNoiseGateOpen (gm, 0), "gate Pink noise: Main LR selecionada → aberto");
        check (autoEqPinkNoiseGateOpen (gm, 3), "gate Pink noise: Bus ativo → aberto");
        gm.outputRef (3).enabled = false;
        check (! autoEqPinkNoiseGateOpen (gm, 3), "gate Pink noise: Bus inativo → BLOQUEADO");
        check (! autoEqPinkNoiseGateOpen (gm, -1) && ! autoEqPinkNoiseGateOpen (gm, 99),
               "gate Pink noise: seleção inválida → BLOQUEADO");

        // Input Off: leitura E medição de microfone bloqueadas (dispatcher +
        // perform, que cobre a medição automática pós-flat e o botão da Etapa 3).
        const auto winSrc = readRepoSource ("Source/AutoEqWindow.cpp");
        const auto startMeas = sourceFromTo (winSrc, "void AutoEqWindow::startMeasurementForCurrentMode",
                                             "void AutoEqWindow::onMeasureDual");
        check (startMeas.contains ("rtaChannel() < 0") && startMeas.contains ("em Off"),
               "Medição bloqueada com Input em Off (dispatcher)");
        const auto perfMeas = sourceFromTo (winSrc, "void AutoEqWindow::performMeasurement",
                                            "void AutoEqWindow::applyMeasurement");
        check (perfMeas.contains ("rtaChannel() < 0"),
               "Medição bloqueada com Input em Off (performMeasurement)");

        // Pink noise: gate no start + auto-stop (panicStop) se a seleção
        // esvaziarem com o ruído ativo.
        const auto startNoise = sourceFromTo (winSrc, "void AutoEqWindow::startPinkNoise()",
                                              "void AutoEqWindow::advanceToStage");
        check (startNoise.contains ("pinkNoiseGateOpen()"),
               "Pink noise: gate de saída selecionada no start");
        const auto meters2 = sourceFromTo (winSrc, "void AutoEqWindow::updateMeters()",
                                           "//==============================================================================\n// Etapa 1:");
        check (meters2.contains ("panicStopPinkNoise()") && meters2.contains ("pinkNoiseGateOpen()"),
               "Pink noise: seleção esvaziada com ruído ativo → panicStop imediato");

        // 48V: botão de ESTADO dedicado (TextButton toggle; ligado = vermelho
        // nítido; desligado = esmaecido) + Off no seletor de Input +
        // desabilitado sem pré (Input Off / Aux estéreo). Readback preservado.
        const auto s1 = sourceFromTo (winSrc, "void AutoEqWindow::showStage1()",
                                      "void AutoEqWindow::showStage2()");
        check (s1.contains ("new juce::TextButton (\"48V\")") && s1.contains ("setClickingTogglesState (true)")
                       && s1.contains ("MixerTheme::danger"),
               "Etapa 1: 48V = botão de estado (desligado esmaecido / ligado vermelho)");
        check (s1.contains ("addItem (juce::String::fromUTF8 (\"Off\"), 0)"),
               "Etapa 1: seletor de Input tem 'Off' (id 0 → canal -1)");
        const auto s2b = sourceFromTo (winSrc, "void AutoEqWindow::showStage2()",
                                       "void AutoEqWindow::showStage3()");
        check (s2b.contains ("new juce::TextButton (\"48V\")")
                       && s2b.contains ("addItem (juce::String::fromUTF8 (\"Off\"), 0)"),
               "Etapa 2: 48V de estado + 'Off' no combo (mesmo padrão)");
        const auto refreshPh = sourceFromTo (winSrc, "void AutoEqWindow::refreshPhantomToggle()",
                                             "void AutoEqWindow::refreshPhantomChannelStatus()");
        check (refreshPh.contains ("setEnabled (ch >= 0 && ch < 16)"),
               "48V desabilitado sem pré (Input Off / Aux estéreo)");
        check (winSrc.contains ("model_.rtaChannel() >= 0 && onRequestPhantomState"),
               "48V: leitura só pedida com canal válido (sem pedido com Input Off)");

        // Bloqueio/liberação por etapa: Etapas 1–3 BLOQUEADAS; Etapa 4
        // LIBERADA; fechar (X/Quit/erro) restaura IMEDIATAMENTE.
        const auto winHdr = readRepoSource ("Source/AutoEqWindow.h");
        check (winHdr.contains ("onMainLockChanged"),
               "Janela: callback de bloqueio/liberação da janela principal");
        check (countOccurrences (winSrc, "notifyMainLock();") >= 4,
               "notifyMainLock() em todas as etapas (1/2/3/4)");
        const auto notify = sourceFromTo (winSrc, "void AutoEqWindow::notifyMainLock()",
                                          "void AutoEqWindow::updateVuMeter()");
        check (notify.contains ("stage_ != Stage::Stage4") && notify.contains ("onMainLockChanged"),
               "Regra: Etapas 1–3 bloqueadas; Etapa 4 liberada (play/pause + A/B)");
        const auto shutdown = sourceFromTo (winSrc, "void AutoEqWindow::safeShutdown()",
                                            "void AutoEqWindow::resized()");
        check (shutdown.contains ("onMainLockChanged (false)"),
               "Fechar (X/Aplicar e fechar/Quit/erro) restaura interatividade imediatamente");

        // Main.cpp: overlay de bloqueio (message thread; consome cliques/foco;
        // SEM runModalLoop) + captura RTA devolve 0 com Input em Off.
        const auto mainSrc = readRepoSource ("Source/Main.cpp");
        check (mainSrc.contains ("win->onMainLockChanged = ") && mainSrc.contains ("setAutoEqMainLock"),
               "Main: gancho de bloqueio/liberação por etapa ligado à janela AutoEQ");
        const auto lockBody = sourceFromTo (mainSrc, "void setAutoEqMainLock (bool locked)",
                                            "void takeAutoEqSnapshot()");
        check (lockBody.contains ("setInterceptsMouseClicks (true, true)")
                       && lockBody.contains ("setWantsKeyboardFocus (true)")
                       && ! lockBody.contains ("runModalLoop"),
               "Main: overlay consome cliques/foco — SEM runModalLoop síncrono");
        const auto fetch = sourceFromTo (mainSrc, "win->onFetchRtaSamples",
                                         "win->onFetchReferenceSamples");
        check (fetch.contains ("live < 0") && fetch.contains ("return 0"),
               "Main: Input em Off → captura RTA devolve 0 (sem leitura de microfone)");
    }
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
    testStage1LabelsAndFullRangeDefault();
    testPanicStopPinkNoiseAfterStart();
    testMeasurementOkStopsNoiseAndKeepsReMeasure();
    testAutoGainSeparatesInputGainFromNoiseLevel();
    testEqValidationOnlyOnSelectedMeasureClick();
    testBackButtonAndCloseKeepRtaMuted();
    testTopCloseVuStage3AbApplyAndDeskStatus();
    testPhantomSyncVuLifecycleAndMainLrApply();
    testFxSlotDirectApply();
    testNativeOutputGeq();
    testNativeGeqWiring();
    testBenchCorrections();

    std::cout << (failures == 0 ? "AutoEqTests OK" : "AutoEqTests FALHOU")
              << " (" << failures << " falhas)" << std::endl;
    return failures == 0 ? 0 : 1;
}

int main()
{
    return runTests();
}
