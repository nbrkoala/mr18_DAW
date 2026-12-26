// Testes do Modo Latência / IEM: estimativa por caminho (reprodução x ao vivo),
// classificação por cor, textos do rodapé, aviso de xruns, seletor de buffer e
// a correlação cruzada do teste de loopback (sinal sintético com atraso/ruído).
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

int main()
{
    testGrades();
    testEstimateNoChain();
    testEstimateChainAndBypass();
    testCalibrationOnlyLive();
    testTextsAndBuffers();
    testLoopbackProbeAndCorrelation();

    if (failures == 0)
        std::cout << "LatencyToolsTests: OK" << std::endl;
    else
        std::cerr << "LatencyToolsTests: " << failures << " falha(s)" << std::endl;

    return failures == 0 ? 0 : 1;
}
