// Testes do Modo Latência / IEM: estimativa por caminho (reprodução x ao vivo),
// classificação por cor, textos do rodapé, aviso de xruns, seletor de buffer,
// a correlação cruzada do teste de loopback (sinal sintético com atraso/ruído)
// e a configuração/calibração do loopback físico (seleção de IO de saída,
// destino físico da mesa, cadeia de plugins e roteamento).
#include "LatencyTools.h"

#include <cmath>
#include <iostream>
#include <vector>

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static bool near (double a, double b, double eps = 1.0e-6)
{
    return std::abs (a - b) <= eps;
}

static bool contains (const juce::String& s, const char* part)
{
    return s.contains (juce::String::fromUTF8 (part));
}

static void testGrades()
{
    using namespace LatencyTools;

    check (gradeForMs (0.0) == Grade::Good, "0 ms = verde");
    check (gradeForMs (4.99) == Grade::Good, "4.99 ms = verde");
    check (gradeForMs (5.0) == Grade::Good, "5.0 ms = verde (limite)");
    check (gradeForMs (5.01) == Grade::Caution, "5.01 ms = ambar");
    check (gradeForMs (10.0) == Grade::Caution, "10.0 ms = ambar (limite)");
    check (gradeForMs (10.01) == Grade::Danger, "10.01 ms = vermelho");
    check (near (samplesToMs (128, 48000.0), 2.6666667, 1.0e-4), "128 @ 48k = 2.667 ms");
    check (near (samplesToMs (64, 48000.0), 1.3333333, 1.0e-4), "64 @ 48k = 1.333 ms");
    check (near (samplesToMs (256, 48000.0), 5.3333333, 1.0e-4), "256 @ 48k = 5.333 ms");
    check (near (samplesToMs (32, 48000.0), 0.6666667, 1.0e-4), "32 @ 48k = 0.667 ms");
    check (near (samplesToMs (512, 48000.0), 10.6666667, 1.0e-4), "512 @ 48k = 10.667 ms");
    check (near (samplesToMs (128, 0.0), 0.0), "taxa zero nao divide por zero");
}

static void testEstimateNoChain()
{
    using namespace LatencyTools;

    LatencyInputs in;
    in.sampleRate = 48000.0;
    in.bufferSize = 128;
    in.outputLatencySamples = 168;    // saida ~3.5 ms (ja inclui o buffer)
    in.inputLatencySamples = 48;      // entrada ~1.0 ms
    in.hasLiveInput = true;

    auto e = computeEstimate (in);
    check (e.valid, "estimativa valida");
    check (near (e.bufferMs, 2.6666667, 1.0e-4), "buffer em ms");
    check (near (e.outputMs, 3.5, 1.0e-6), "saida em ms");
    check (near (e.inputMs, 1.0, 1.0e-6), "entrada em ms");
    check (near (e.chainMs, 0.0), "sem cadeia = 0");
    check (near (e.playbackMs, 3.5, 1.0e-6), "reproducao = saida (sem plugins)");
    check (near (e.liveMs, 4.5, 1.0e-6), "ao vivo = entrada + saida");
    check (e.playbackGrade == Grade::Good && e.liveGrade == Grade::Good, "caminhos verdes");
    check (e.worstChainChannel == -1, "sem canal de cadeia");

    in.hasLiveInput = false;
    e = computeEstimate (in);
    check (e.liveMs == 0.0, "sem entrada ativa nao ha caminho ao vivo");
    check (contains (chipHeadline (e), "3.5 ms"), "chip sem entrada usa reproducao");
}

static void testEstimateChainAndBypass()
{
    using namespace LatencyTools;

    LatencyInputs in;
    in.sampleRate = 48000.0;
    in.bufferSize = 128;
    in.outputLatencySamples = 0;
    in.inputLatencySamples = 0;
    in.worstChainSamples = 960;       // 20 ms (pior canal)
    in.worstChainChannel = 2;         // Canal 3
    in.hasLiveInput = true;

    auto e = computeEstimate (in);
    check (near (e.chainMs, 20.0), "cadeia de 960 smp = 20 ms");
    check (e.worstChainChannel == 2, "canal da pior cadeia preservado");
    check (near (e.playbackMs, 0.0), "reproducao sem plugins = so saida");
    check (near (e.liveMs, 20.0), "ao vivo inclui a cadeia");
    check (e.liveGrade == Grade::Danger, "ao vivo com 20 ms = vermelho");
    check (e.playbackGrade == Grade::Good, "reproducao crua = verde");
    check (contains (detailText (e), "cadeia +20.0 ms (Canal 3)"), "detalhe mostra pior cadeia e canal");
    check (contains (chipHeadline (e), "IEM 20.0 ms"), "chip mostra caminho ao vivo");

    in.processPluginsOnPlayback = true;
    e = computeEstimate (in);
    check (near (e.playbackMs, 20.0), "reproducao com plugins inclui a cadeia");
    check (e.playbackGrade == Grade::Danger, "reproducao com 20 ms = vermelho");
    check (e.chainInPlayback, "flag de cadeia na reproducao");

    in.bypassAll = true;
    e = computeEstimate (in);
    check (near (e.chainMs, 0.0), "bypass geral zera a cadeia");
    check (e.worstChainChannel == -1, "bypass geral esconde o canal");
    check (near (e.liveMs, 0.0), "bypass geral: ao vivo so entrada+saida");
    check (e.liveGrade == Grade::Good, "bypass geral volta ao verde");
    check (! e.chainInPlayback, "bypass geral tira plugins da reproducao");
}

static void testCalibrationOnlyLive()
{
    using namespace LatencyTools;

    LatencyInputs in;
    in.sampleRate = 48000.0;
    in.bufferSize = 64;
    in.outputLatencySamples = 96;     // 2 ms
    in.inputLatencySamples = 48;      // 1 ms
    in.hasLiveInput = true;

    auto base = computeEstimate (in);
    check (near (base.liveMs, 3.0, 1.0e-6), "ao vivo base 3 ms");
    check (near (base.playbackMs, 2.0, 1.0e-6), "reproducao base 2 ms");

    in.calibrationOffsetMs = 0.5;
    auto cal = computeEstimate (in);
    check (near (cal.liveMs, 3.5, 1.0e-6), "calibracao soma so no ao vivo");
    check (near (cal.playbackMs, 2.0, 1.0e-6), "calibracao nao mexe na reproducao");
    check (near (cal.calibrationMs, 0.5), "delta de calibracao exposto");
    check (contains (detailText (cal), "loopback +0.5 ms"), "detalhe mostra a calibracao");
    check (chipGrade (cal) == Grade::Good, "chip 3.5 ms continua verde");

    in.calibrationOffsetMs = -5.0;
    auto neg = computeEstimate (in);
    check (near (neg.liveMs, 0.0), "calibracao negativa nao gera latencia negativa");
}

static void testTextsAndBuffers()
{
    using namespace LatencyTools;

    const double sr = 48000.0;
    check (contains (bufferChoiceLabel (128, sr), "128  (2.67 ms)"), "rotulo do buffer 128");
    check (contains (bufferChoiceLabel (96, sr), "96  (2.00 ms)"), "rotulo do buffer 96");
    check (contains (bufferChoiceLabel (64, 0.0), "1.33 ms"), "label usa 48k quando taxa zero");

    check (nextLargerBuffer (32) == 64, "32 -> 64");
    check (nextLargerBuffer (64) == 96, "64 -> 96");
    check (nextLargerBuffer (96) == 128, "96 -> 128");
    check (nextLargerBuffer (128) == 256, "128 -> 256");
    check (nextLargerBuffer (256) == 512, "256 -> 512");
    check (nextLargerBuffer (512) == 0, "512 nao tem proximo");
    check (nextLargerBuffer (100) == 128, "valor fora da lista");
    check (nextLargerBuffer (80) == 96, "80 (fora da lista) -> 96");

    check (xrunWarningText (0, 128).isEmpty(), "sem xruns = sem aviso");
    check (contains (xrunWarningText (3, 128), "Xruns: 3"), "aviso mostra contagem");
    check (contains (xrunWarningText (3, 128), "considere buffer 256"), "aviso 128 sugere 256");
    check (contains (xrunWarningText (1, 512), "USB"), "aviso no 512 fala da USB");

    LatencyInputs in;
    in.sampleRate = 48000.0;
    in.bufferSize = 128;
    in.outputLatencySamples = 168;
    in.inputLatencySamples = 48;
    in.worstChainSamples = 96;        // 2 ms
    in.worstChainChannel = 3;         // Canal 4
    in.hasLiveInput = true;

    auto e = computeEstimate (in);
    const auto b = detailText (e);
    check (contains (b, "buffer 128 (2.7 ms)"), "detalhe: buffer");
    check (contains (b, "saida +3.5 ms") || contains (b, "saída +3.5 ms"), "detalhe: saida");
    check (contains (b, "entrada +1.0 ms"), "detalhe: entrada");
    check (contains (b, "cadeia +2.0 ms (Canal 4)"), "detalhe: cadeia");
    check (contains (b, "ao vivo 6.5 ms"), "detalhe: total ao vivo");
    check (contains (b, "reproducao 3.5 ms") || contains (b, "reprodução 3.5 ms"), "detalhe: reproducao");
    check (contains (tooltipText (e), "Verde"), "tooltip explica as cores");

    // Sem plugins: detalhe diz que nao ha latencia de plugins.
    LatencyInputs noChain = in;
    noChain.worstChainSamples = 0;
    check (contains (detailText (computeEstimate (noChain)), "sem lat"), "detalhe sem plugins");
}

static void testLoopbackProbeAndCorrelation()
{
    using namespace LatencyTools::Loopback;

    const auto probe = makeProbeSignal();
    check ((int) probe.size() == kProbeLength, "tamanho do sinal de teste");

    double energy = 0.0;
    bool tailZero = true;

    for (int i = 0; i < (int) probe.size(); ++i)
    {
        energy += probe[(size_t) i] * probe[(size_t) i];

        if (i >= kProbeBody && probe[(size_t) i] != 0.0f)
            tailZero = false;
    }

    check (energy > 100.0, "sinal de teste tem energia");
    check (tailZero, "cauda do sinal de teste e silencio");

    if (failures > 0)
        return;

    const double sr = 48000.0;
    const int maxLag = maxLagSamples (sr);
    check (maxLag == 12000, "lag maximo = 250 ms @ 48k");

    // Eco sintetico: probe atrasado de `delay` amostras, ganho 0.8 + ruido deterministico.
    auto makeCapture = [&] (int delay, int capLen, double noiseAmp, double gain)
    {
        std::vector<float> cap ((size_t) capLen, 0.0f);
        std::uint32_t rng = 0x12345678u;

        for (int i = 0; i < capLen; ++i)
        {
            const int src = i - delay;

            if (src >= 0 && src < (int) probe.size())
                cap[(size_t) i] += (float) gain * probe[(size_t) src];

            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const double n = ((double) (rng & 0xFFFFu) / 32767.5 - 1.0) * noiseAmp;
            cap[(size_t) i] += (float) n;
        }

        return cap;
    };

    // Atraso 37 amostras @ 48k = 0.7708 ms.
    {
        const int delay = 37;
        auto cap = makeCapture (delay, kProbeLength + maxLag, 0.05, 0.8);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr);
        check (r.valid, "delay 37 detectado");
        check (r.delaySamples == delay, "delay 37 exato mesmo com ruido/ganho");
        check (near (r.delayMs, 1000.0 * delay / sr, 1.0e-9), "delay 37 em ms");
        check (r.confidence > 0.9, "confianca alta no delay 37");
    }

    // Atraso zero (cabo direto): ainda detecta.
    {
        auto cap = makeCapture (0, kProbeLength + maxLag, 0.0, 1.0);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr);
        check (r.valid && r.delaySamples == 0, "delay zero detectado");
        check (near (r.delayMs, 0.0), "delay zero em ms");
    }

    // Atraso tipico de mesa USB (~2000 amostras = 41.67 ms @ 48k), atenuado.
    {
        const int delay = 2000;
        auto cap = makeCapture (delay, kProbeLength + maxLag, 0.01, 0.1);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr);
        check (r.valid && r.delaySamples == delay, "delay 2000 com sinal fraco");
        check (near (r.delayMs, 1000.0 * delay / sr, 1.0e-9), "delay 2000 em ms");
    }

    // Silencio na entrada: nao detecta.
    {
        std::vector<float> cap ((size_t) (kProbeLength + maxLag), 0.0f);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr);
        check (! r.valid, "silencio nao detecta atraso");
    }

    // So ruido (sem retorno do sinal): nao detecta.
    {
        auto cap = makeCapture (kProbeLength + maxLag + 10, kProbeLength + maxLag, 0.2, 0.0);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr);
        check (! r.valid, "ruido sem probe nao detecta atraso");
    }

    // Captura curta demais / ponteiros nulos / taxa invalida: invalido, sem crash.
    {
        std::vector<float> cap (100, 0.0f);
        check (! findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr).valid,
               "captura menor que o probe e invalida");
        check (! findDelay (nullptr, (int) probe.size(), cap.data(), (int) cap.size(), maxLag, sr).valid,
               "probe nulo e invalido");
        check (! findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), maxLag, 0.0).valid,
               "taxa zero e invalida");
    }

    // Limite de busca: atraso maior que maxLag nao pode ser reportado como o atraso verdadeiro.
    {
        const int delay = 4500;
        auto cap = makeCapture (delay, kProbeLength + maxLag, 0.0, 1.0);
        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), (int) cap.size(), 1000, sr);
        check (! r.valid || r.delaySamples != delay, "maxLag limita a busca");
    }

    // First arrival: sinal direto + eco posterior mais forte. O atraso reportado
    // deve ser o do sinal DIRETO (primeira chegada), nunca o do eco.
    {
        const int direct = 600;
        const int echo = 4000;
        const int capLen = kProbeLength + maxLag;
        std::vector<float> cap ((size_t) capLen, 0.0f);

        for (int i = 0; i < capLen; ++i)
        {
            const int s1 = i - direct;
            if (s1 >= 0 && s1 < (int) probe.size())
                cap[(size_t) i] += 0.6f * probe[(size_t) s1];   // direto

            const int s2 = i - echo;
            if (s2 >= 0 && s2 < (int) probe.size())
                cap[(size_t) i] += 1.0f * probe[(size_t) s2];   // eco (mais forte)
        }

        auto r = findDelay (probe.data(), (int) probe.size(), cap.data(), cap.size(), maxLag, sr);
        check (r.valid, "first arrival: detecta com direto + eco");
        check (r.delaySamples == direct, "first arrival: reporta o direto, nao o eco");
    }
}

static void testLoopbackRoutingAndCalibration()
{
    using namespace LatencyTools;
    using namespace LatencyTools::Loopback;

    const double sr = 48000.0;

    // --- calibrationDeltaMs: medido - driver(in+out) - cadeia declarada ---
    // driver 48 + 168 = 216 smp @ 48k = 4.5 ms; medido 7.0; cadeia 2.0 -> delta 0.5
    check (near (calibrationDeltaMs (7.0, 48, 168, 2.0, sr), 0.5, 1.0e-9),
           "delta = medido - driver - cadeia");
    check (near (calibrationDeltaMs (5.0, 48, 168, 0.0, sr), 0.5, 1.0e-9),
           "delta sem plugins");
    // Amostras/cadeia negativas contam como zero: driver = 168 smp = 3.5 ms.
    check (near (calibrationDeltaMs (7.0, -50, 168, -3.0, sr), 3.5, 1.0e-9),
           "amostras/cadeia negativas sao zero");
    // Taxa zero: driver = 0 (nao divide por zero); delta = medido - cadeia.
    check (near (calibrationDeltaMs (7.0, 48, 168, 2.0, 0.0), 5.0, 1.0e-9),
           "taxa zero nao divide por zero");

    // --- totalLabel: explicita se o TOTAL inclui plugins ---
    check (contains (totalLabel (7.0, true), "TOTAL AO VIVO (com plugins): 7.0 ms"), "total com plugins");
    check (contains (totalLabel (5.0, false), "TOTAL (interface): 5.0 ms"), "total interface");
    check (contains (totalLabel (-1.0, false), "0.0 ms"), "total negativo vira zero");

    // --- measurementBreakdown: composicao do delta ---
    {
        const auto b = measurementBreakdown (7.0, 48, 168, 2.0, sr);
        check (contains (b, "Driver (in+out) 4.5 ms"), "breakdown driver");
        check (contains (b, "cadeia declarada 2.0 ms"), "breakdown cadeia declarada");
        check (contains (b, "delta +0.5 ms"), "breakdown delta positivo");

        const auto neg = measurementBreakdown (3.0, 48, 168, 0.0, sr);
        check (contains (neg, "delta -1.5 ms"), "breakdown delta negativo");
        check (contains (measurementBreakdown (3.0, 48, 168, -5.0, sr), "cadeia declarada 0.0 ms"),
               "breakdown cadeia negativa vira zero");
    }

    // --- chainSummary: modo de medicao (com/sem plugins, bypass, sem plugins) ---
    {
        RoutingConfig c;
        c.outputChannel = 15;
        c.inputChannel = 15;

        check (contains (chainSummary (c), "desligada"), "resumo sem cadeia");
        check (contains (chainSummary (c), "plugins fora"), "resumo sem cadeia exclui plugins");

        c.chainChannel = 2;
        c.chainPluginCount = 2;
        c.chainDeclaredMs = 3.0;
        auto s = chainSummary (c);
        check (contains (s, "canal 3"), "resumo mostra canal da cadeia");
        check (contains (s, "2 plugins"), "resumo plural plugins");
        check (contains (s, "+3.0 ms declarados"), "resumo mostra ms declarados");
        check (contains (s, "inclui a cadeia"), "resumo diz que TOTAL inclui cadeia");

        c.chainPluginCount = 1;
        c.chainDeclaredMs = 0.0;
        s = chainSummary (c);
        check (contains (s, "1 plugin") && ! contains (s, "1 plugins"), "resumo singular plugin");
        check (! contains (s, "declarados"), "sem ms declarados nao aparece");

        c.chainPluginCount = 0;
        check (contains (chainSummary (c), "sem plugins carregados"), "resumo canal sem plugins");

        c.chainPluginCount = 2;
        c.bypassAll = true;
        check (contains (chainSummary (c), "Bypass geral ligado"), "resumo bypass geral");
    }

    // --- routingGuide: orientacao da mesa (sem inventar OSC) ---
    {
        RoutingConfig c;
        check (contains (routingGuide (c), "Escolha IO de Saída (Output USB), Destino físico e Input (Return)"),
               "guia sem canais");

        c.outputChannel = 15;   // Output USB 16
        check (contains (routingGuide (c), "Escolha IO de Saída (Output USB)"), "guia sem entrada");

        c.inputChannel = 3;     // Input USB 4
        const auto g = routingGuide (c);   // destino padrao = Main LR
        check (contains (g, "Canal 16: fonte = retorno USB (RTN) da Output USB 16"), "guia canal/fonte RTN");
        check (contains (g, "Destino físico: Main LR"), "guia destino padrao Main LR");
        check (contains (g, "saída XLR"), "guia saida XLR");
        check (contains (g, "cabo XLR"), "guia cabo XLR");
        check (contains (g, "não use microfone"), "guia avisa para nao usar microfone");
        check (contains (g, "Input USB 4"), "guia Input USB");
        check (contains (g, "NÃO escreve Aux/Bus/Main LR/Ch Direct via OSC"),
               "guia avisa que OSC nao roteia Aux/Bus/Main/Ch Direct");
        check (contains (g, "Ligação: Output USB 16"), "guia ligacao saida");
        check (! contains (g, "Input USB 16"), "guia nao confunde canal de entrada com saida");
        check (juce::StringArray::fromLines (g).size() >= 8, "guia tem passos em linhas separadas");
    }

    // --- Integracao: plugins incluidos no TOTAL nao sao contados duas vezes ---
    {
        // driver: 48 + 168 = 216 smp = 4.5 ms; cadeia declarada 960 smp = 20 ms.
        // Medido com plugins = 27.0 ms -> delta = 27.0 - 4.5 - 20.0 = 2.5 ms.
        LatencyInputs in;
        in.sampleRate = sr;
        in.bufferSize = 128;
        in.inputLatencySamples = 48;
        in.outputLatencySamples = 168;
        in.worstChainSamples = 960;
        in.worstChainChannel = 2;
        in.hasLiveInput = true;

        const double measuredMs = 27.0;
        const double chainMs = samplesToMs (960, sr);
        const double delta = calibrationDeltaMs (measuredMs, 48, 168, chainMs, sr);
        check (near (delta, 2.5, 1.0e-9), "delta com cadeia = 2.5 ms");
        check (near (chainMs, 20.0, 1.0e-9), "cadeia declarada 20 ms");

        in.calibrationOffsetMs = delta;
        const auto e = computeEstimate (in);
        check (near (e.liveMs, measuredMs, 1.0e-9),
               "ao vivo reconstroi o TOTAL medido sem contar plugins duas vezes");
        check (e.liveGrade == Grade::Danger, "27 ms = vermelho");
    }
}

static void testLoopbackOutputSelection()
{
    using namespace LatencyTools::Loopback;

    // --- IO de saida/entrada: TODOS os canais ativos do AudioDeviceManager ---
    juce::StringArray outs;
    juce::StringArray ins;

    for (int i = 1; i <= 18; ++i)
    {
        outs.add (juce::String::fromUTF8 ("MR18 USB Output ") + juce::String (i));
        ins.add (juce::String::fromUTF8 ("MR18 USB Input ") + juce::String (i));
    }

    check (outs.size() == 18 && ins.size() == 18, "18 canais ativos de saida e entrada");

    // Rotulo com numero e nome real do driver; todas as 18 saidas sao listadas.
    check (contains (outputIoLabel (0, outs[0]), "Out 1  -  MR18 USB Output 1"), "rotulo Out 1 com nome do driver");
    check (contains (outputIoLabel (17, outs[17]), "Out 18  -  MR18 USB Output 18"), "rotulo Out 18 com nome do driver");
    check (contains (outputIoLabel (4, {}), "Out 5") && ! contains (outputIoLabel (4, {}), " - "),
           "rotulo de saida sem nome do driver");
    check (contains (inputIoLabel (3, ins[3]), "In 4  -  MR18 USB Input 4"), "rotulo In 4 com nome do driver");

    // Id do ComboBox (1..N) -> indice 0-based passado ao motor de medicao.
    check (channelIndexForSavedId (1, outs.size()) == 0, "id 1 = canal 0");
    check (channelIndexForSavedId (16, outs.size()) == 15, "id 16 = canal 15 (Out 16)");
    check (channelIndexForSavedId (18, outs.size()) == 17, "id 18 = canal 17 (Out 18)");
    check (channelIndexForSavedId (-1, outs.size()) == 17, "sem selecao salva = ultimo canal");
    check (channelIndexForSavedId (0, outs.size()) == 17, "id zero cai no ultimo canal");
    check (channelIndexForSavedId (19, outs.size()) == 17, "id fora de faixa cai no ultimo canal");
    check (channelIndexForSavedId (1, 0) == -1, "sem canais = -1");

    // Qualquer saida ativa e valida (nao so canais de gravacao/faixa).
    check (! isValidChannelIndex (-1, outs.size()), "canal -1 invalido");
    check (isValidChannelIndex (0, outs.size()), "Out 1 valido");
    check (isValidChannelIndex (16, outs.size()), "canal 16 (Out 17) valido");
    check (isValidChannelIndex (17, outs.size()), "Out 18 valido");
    check (! isValidChannelIndex (18, outs.size()), "Out 19 invalido");

    // --- Destino fisico: Main LR, Bus 1-6, Aux 1-6, Ch Direct ---
    check (kNumPhysicalDestinations == 14, "14 destinos fisicos");
    check (physicalDestinationLabel (0) == juce::String ("Main LR"), "destino 0 = Main LR");
    check (physicalDestinationLabel (1) == juce::String ("Bus 1"), "destino 1 = Bus 1");
    check (physicalDestinationLabel (6) == juce::String ("Bus 6"), "destino 6 = Bus 6");
    check (physicalDestinationLabel (7) == juce::String ("Aux 1"), "destino 7 = Aux 1");
    check (physicalDestinationLabel (12) == juce::String ("Aux 6"), "destino 12 = Aux 6");
    check (physicalDestinationLabel (13) == juce::String ("Ch Direct"), "destino 13 = Ch Direct");
    check (physicalDestinationLabel (-1) == juce::String ("Main LR")
               && physicalDestinationLabel (99) == juce::String ("Main LR"),
           "destino fora de faixa vira Main LR");
    check (clampPhysicalDestination (-7) == 0 && clampPhysicalDestination (999) == 0,
           "indice de destino fora de faixa cai em Main LR");

    // Persistencia no preset: id do ComboBox <-> indice salvo em settings.xml.
    for (int i = 0; i < kNumPhysicalDestinations; ++i)
    {
        const int savedId = physicalDestinationSavedId (i);
        check (savedId == i + 1, "id salvo = indice + 1");
        check (physicalDestinationForSavedId (savedId) == i, "id salvo volta ao indice");
    }

    check (physicalDestinationForSavedId (-5) == 0 && physicalDestinationForSavedId (99) == 0,
           "id salvo invalido cai em Main LR");

    // --- RoutingConfig: IO de saida (qualquer canal) + destino fisico no guia ---
    {
        RoutingConfig c;
        c.outputChannel = 17;   // Out 18 (alem dos 16 canais de cadeia)
        c.inputChannel = 5;     // Input USB 6
        c.physicalDestination = (int) PhysicalDestination::Bus3;

        check (contains (routingGuide (c), "Output USB 18"), "guia usa a saida escolhida (Out 18)");
        check (contains (routingGuide (c), "Input USB 6"), "guia usa a entrada escolhida (Input 6)");
        check (contains (routingGuide (c), "Destino físico: Bus 3"), "guia mostra Bus 3");
        check (contains (routingGuide (c), "roteie o Bus 3 para a saída XLR escolhida"),
               "guia manda rotear o Bus 3 para a XLR");
        check (contains (routingGuide (c), "mesa (Bus 3)"), "ligacao cita o destino fisico");

        c.physicalDestination = (int) PhysicalDestination::Aux2;
        check (contains (routingGuide (c), "Destino físico: Aux 2")
                   && contains (routingGuide (c), "no Aux 2"),
               "guia mostra Aux 2");

        c.physicalDestination = (int) PhysicalDestination::ChDirect;
        check (contains (routingGuide (c), "Destino físico: Ch Direct")
                   && contains (routingGuide (c), "Direct Out do canal"),
               "guia mostra Ch Direct");

        c.physicalDestination = 999;   // fora de faixa -> Main LR
        check (contains (routingGuide (c), "Destino físico: Main LR"),
               "destino invalido no guia vira Main LR");

        // Cadeia usa o proprio indice do IO de Saida (1:1 com o loop ao vivo).
        check (chainChannelForOutput (17, false) == -1, "sem plugins = sem canal de cadeia");
        check (chainChannelForOutput (17, true) == 17, "com plugins = canal da cadeia e o IO de saida");
        check (chainChannelForOutput (0, true) == 0, "com plugins no canal 0");
    }
}

static void testAudioTelemetry()
{
    using namespace LatencyTools;

    // effectiveXruns: maior entre driver e lacunas de callback (sem contar em dobro).
    {
        AudioHealth h;
        check (h.effectiveXruns() == 0, "sem xruns = 0");
        h.xruns = 2;
        h.callbackXruns = 5;
        check (h.effectiveXruns() == 5, "lacunas de callback maiores que o driver prevalecem");
        h.xruns = 9;
        h.callbackXruns = 4;
        check (h.effectiveXruns() == 9, "xruns do driver maiores prevalecem");
    }

    // Aviso: xruns/dropouts têm prioridade sobre silêncio.
    {
        AudioHealth h;
        h.hasTelemetry = true;
        h.recording = true;
        check (audioWarningText (h, 128).isEmpty(), "gravando sem falhas nem silencio = sem aviso");

        h.silenceSeconds = 1.5;
        check (audioWarningText (h, 128).isEmpty(), "silencio curto (<3 s) nao avisa");

        h.silenceSeconds = 3.2;
        h.longestSilenceSeconds = 7.0;
        h.totalSilentSeconds = 12.0;
        check (contains (audioWarningText (h, 128), "Silêncio há 3 s"), "aviso de silencio mostra segundos");
        check (contains (audioWarningText (h, 128), "maior 7.0 s"), "aviso de silencio inclui maior trecho");
        check (contains (audioHealthTooltip (h), "silêncio atual 3.2 s"), "tooltip mostra silencio atual");
        check (contains (audioHealthTooltip (h), "Aviso: silêncio contínuo"), "tooltip avisa silencio na gravacao");

        h.silenceSeconds = 4.0;
        h.recording = false;
        check (audioWarningText (h, 128).isEmpty(), "fora da gravacao nao avisa silencio");

        h.recording = true;
        h.callbackXruns = 2;
        h.dropouts = 3;
        const auto w = audioWarningText (h, 128);
        check (contains (w, "Xruns: 2"), "aviso prioriza xruns");
        check (contains (w, "dropouts: 3"), "aviso mostra dropouts");
        check (contains (w, "considere buffer 256"), "aviso sugere buffer maior");
        check (! contains (w, "Silêncio"), "xruns substituem o aviso de silencio");

        h.callbackXruns = 0;
        h.dropouts = 1;
        check (contains (audioWarningText (h, 512), "USB"), "buffer maximo fala da USB");
        check (contains (audioHealthTooltip (h), "dropouts de gravação 1"), "tooltip mostra dropouts");
        check (contains (audioHealthTooltip (h), "xruns driver 0"), "tooltip mostra xruns do driver");
    }

    // Sem telemetria e sem contadores = tooltip vazio (não polui o rodapé).
    {
        AudioHealth h;
        check (audioHealthTooltip (h).isEmpty(), "tooltip vazio sem telemetria");
        h.silenceSeconds = 1.0;
        h.longestSilenceSeconds = 2.0;
        h.recordedSeconds = 10.0;
        h.hasTelemetry = true;
        check (contains (audioHealthTooltip (h), "Gravação: 10.0 s"), "tooltip mostra tempo gravado");
    }
}

int main()
{
    testGrades();
    testEstimateNoChain();
    testEstimateChainAndBypass();
    testCalibrationOnlyLive();
    testTextsAndBuffers();
    testLoopbackProbeAndCorrelation();
    testLoopbackRoutingAndCalibration();
    testLoopbackOutputSelection();
    testAudioTelemetry();

    if (failures == 0)
        std::cout << "LatencyToolsTests: OK" << std::endl;
    else
        std::cerr << "LatencyToolsTests: " << failures << " falha(s)" << std::endl;

    return failures == 0 ? 0 : 1;
}
