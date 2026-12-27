#pragma once

// Modo Latência / IEM — lógica pura (sem JUCE de áudio/GUI):
//  - estimativa de latência por caminho (reprodução e monitoração ao vivo);
//  - classificação por cor (referência IEM Shure: <=5 ms verde, 5-10 âmbar, >10 vermelho);
//  - texto do chip/rodapé e das opções de buffer;
//  - sinal de teste + correlação cruzada do teste de loopback (Fase 2).
//
// O cálculo é uma ESTIMATIVA declarada pelo driver (AudioIODevice) + latência
// declarada pelos plugins. A latência real do MR18 (conversores + USB) só é
// medida pelo teste de loopback.

#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace LatencyTools
{
    // Referência Shure (IEM): <=5 ms confortável, 5-10 ms aceitável para wedge,
    // >10 ms perceptível. A latência é cumulativa (mesa + wireless + plugins).
    constexpr double kIemGreenMaxMs = 5.0;
    constexpr double kIemAmberMaxMs = 10.0;

    // Alvo por plugin (aviso âmbar quando um slot declara mais que isso).
    constexpr double kPluginWarnMs = 2.0;

    // Opções do seletor rápido de buffer (amostras), em ordem crescente.
    // 96 entra entre 64 e 128: algumas interfaces aceitam esse valor intermediário.
    constexpr int kBufferChoices[] = { 32, 64, 96, 128, 256, 512 };
    constexpr int kNumBufferChoices = 6;

    enum class Grade { Good, Caution, Danger };

    inline Grade gradeForMs (double ms)
    {
        if (ms <= kIemGreenMaxMs) return Grade::Good;
        if (ms <= kIemAmberMaxMs) return Grade::Caution;
        return Grade::Danger;
    }

    inline double samplesToMs (int samples, double sampleRate)
    {
        return sampleRate > 0.0 ? 1000.0 * (double) juce::jmax (0, samples) / sampleRate : 0.0;
    }

    // Formata ms com 1 casa (ex.: "3.8"). Negativo vira 0.
    inline juce::String formatMs (double ms, int decimals = 1)
    {
        return juce::String (juce::jmax (0.0, ms), decimals);
    }

    struct LatencyInputs
    {
        double sampleRate = 0.0;
        int bufferSize = 0;
        int inputLatencySamples = 0;
        int outputLatencySamples = 0;
        int worstChainSamples = 0;        // MAIOR latência de cadeia entre os canais (canais correm em paralelo!)
        int worstChainChannel = -1;       // 0-based; -1 = nenhum canal com latência
        bool hasLiveInput = false;        // há entrada ativa (monitoração ao vivo existe)
        bool processPluginsOnPlayback = false;
        bool bypassAll = false;
        double calibrationOffsetMs = 0.0; // real (loopback) - estimado do driver; aplicado só ao caminho ao vivo
    };

    struct LatencyEstimate
    {
        bool valid = false;
        double sampleRate = 0.0;
        int bufferSize = 0;
        double bufferMs = 0.0;
        double inputMs = 0.0;
        double outputMs = 0.0;
        double chainMs = 0.0;
        double calibrationMs = 0.0;
        double playbackMs = 0.0;          // saída (+ cadeia se processar plugins na reprodução)
        double liveMs = 0.0;              // entrada + cadeia + saída + calibração
        int worstChainSamples = 0;
        int worstChainChannel = -1;       // 0-based
        bool hasLiveInput = false;
        bool chainInPlayback = false;
        bool bypassAll = false;
        Grade playbackGrade = Grade::Good;
        Grade liveGrade = Grade::Good;
    };

    inline LatencyEstimate computeEstimate (const LatencyInputs& in)
    {
        LatencyEstimate e;
        e.sampleRate = in.sampleRate;
        e.bufferSize = in.bufferSize;

        if (in.sampleRate <= 0.0)
            return e;

        e.valid = true;
        e.bufferMs = samplesToMs (in.bufferSize, in.sampleRate);
        e.outputMs = samplesToMs (in.outputLatencySamples, in.sampleRate);
        e.inputMs = samplesToMs (in.inputLatencySamples, in.sampleRate);

        const int chainSamples = in.bypassAll ? 0 : juce::jmax (0, in.worstChainSamples);
        e.chainMs = samplesToMs (chainSamples, in.sampleRate);
        e.worstChainSamples = chainSamples;
        e.worstChainChannel = chainSamples > 0 ? in.worstChainChannel : -1;
        e.bypassAll = in.bypassAll;
        e.hasLiveInput = in.hasLiveInput;
        e.chainInPlayback = in.processPluginsOnPlayback && ! in.bypassAll;
        e.calibrationMs = in.calibrationOffsetMs;

        e.playbackMs = juce::jmax (0.0, e.outputMs + (e.chainInPlayback ? e.chainMs : 0.0));
        e.liveMs = in.hasLiveInput
                     ? juce::jmax (0.0, e.inputMs + e.chainMs + e.outputMs + e.calibrationMs)
                     : 0.0;

        e.playbackGrade = gradeForMs (e.playbackMs);
        e.liveGrade = gradeForMs (e.liveMs);
        return e;
    }

    inline juce::String channelLabel (int channel0Based)
    {
        return channel0Based >= 0 ? ("Canal " + juce::String (channel0Based + 1)) : juce::String();
    }

    // Texto curto do chip (com a cor definida pelo grade do caminho principal).
    inline juce::String chipHeadline (const LatencyEstimate& e)
    {
        if (! e.valid)
            return "IEM --";

        return juce::String::fromUTF8 (e.hasLiveInput ? "IEM " : "Sa\u00edda ") + formatMs (e.hasLiveInput ? e.liveMs : e.playbackMs) + " ms";
    }

    inline Grade chipGrade (const LatencyEstimate& e)
    {
        return e.hasLiveInput ? e.liveGrade : e.playbackGrade;
    }

    // Linha de detalhe: buffer, saída, entrada, pior cadeia, ao vivo e reprodução.
    inline juce::String detailText (const LatencyEstimate& e)
    {
        if (! e.valid)
            return juce::String::fromUTF8 ("Sem dispositivo de áudio");

        const auto sep = juce::String::fromUTF8 (" | ");
        juce::String s;
        s << "buffer " << e.bufferSize << " (" << formatMs (e.bufferMs) << " ms)"
          << sep << juce::String::fromUTF8 ("saída +") << formatMs (e.outputMs) << " ms";

        if (e.hasLiveInput)
            s << sep << juce::String::fromUTF8 ("entrada +") << formatMs (e.inputMs) << " ms";

        if (e.chainMs > 0.0)
            s << sep << juce::String::fromUTF8 ("cadeia +") << formatMs (e.chainMs)
              << " ms (" << channelLabel (e.worstChainChannel) << ")";
        else
            s << sep << juce::String::fromUTF8 ("sem latência de plugins");

        if (e.hasLiveInput)
            s << sep << juce::String::fromUTF8 ("ao vivo ") << formatMs (e.liveMs) << " ms";

        s << sep << juce::String::fromUTF8 ("reprodução ") << formatMs (e.playbackMs) << " ms";

        if (std::abs (e.calibrationMs) > 1.0e-9)
            s << sep << "loopback " << (e.calibrationMs >= 0.0 ? "+" : "-")
              << formatMs (std::abs (e.calibrationMs)) << " ms";

        return s;
    }

    inline juce::String tooltipText (const LatencyEstimate& e)
    {
        auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };
        juce::String t;
        t << u ("Latência estimada (driver + plugins). ")
          << u ("Verde até ") << formatMs (kIemGreenMaxMs) << u (" ms | âmbar ")
          << formatMs (kIemGreenMaxMs) << "-" << formatMs (kIemAmberMaxMs)
          << u (" ms | vermelho acima de ") << formatMs (kIemAmberMaxMs) << u (" ms (referência IEM Shure).\n")
          << u ("A latência dos plugins é somada dentro de cada canal e os canais correm em paralelo: vale a PIOR cadeia.\n")
          << u ("O buffer do driver já entra em saída/entrada do JUCE (não é somado de novo).\n")
          << u ("Use 'Medir...' com um cabo de loopback para medir a latência real (conversor + USB) da mesa.\n");

        if (e.valid)
        {
            t << u ("Ao vivo: entrada ") << formatMs (e.inputMs) << u (" + cadeia ") << formatMs (e.chainMs)
              << u (" + saída ") << formatMs (e.outputMs) << " = " << formatMs (e.liveMs) << " ms.\n"
              << u ("Reprodução: saída ") << formatMs (e.outputMs)
              << (e.chainInPlayback ? (u (" + cadeia ") + formatMs (e.chainMs)) : u (" (sem plugins)"))
              << " = " << formatMs (e.playbackMs) << " ms.";
        }

        return t;
    }

    inline juce::String bufferChoiceLabel (int samples, double sampleRate)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        return juce::String (samples) + "  (" + formatMs (samplesToMs (samples, sr), 2) + " ms)";
    }

    // Próximo buffer maior que o atual na lista (0 se já está no maior).
    inline int nextLargerBuffer (int bufferSize)
    {
        for (int i = 0; i < kNumBufferChoices; ++i)
            if (kBufferChoices[i] > bufferSize)
                return kBufferChoices[i];

        return 0;
    }

    inline juce::String xrunWarningText (int xruns, int bufferSize)
    {
        if (xruns <= 0)
            return {};

        const int bigger = nextLargerBuffer (bufferSize);
        juce::String s;
        s << "Xruns: " << xruns << " | ";

        if (bigger > 0)
            s << "considere buffer " << bigger;
        else
            s << "feche apps pesados e verifique a USB";

        return s;
    }

    //==========================================================================
    // Telemetria de áudio (não-bloqueante): xruns do driver, lacunas de
    // callback detectadas pelo hostTime, dropouts de gravação e silêncio
    // contínuo durante a gravação. Os contadores atômicos vivem no
    // DryRecorder (thread de áudio); aqui ficam só os valores já lidos na
    // message thread e o texto puro (testável).
    //==========================================================================
    constexpr double kSilenceWarnSeconds = 3.0;

    struct AudioHealth
    {
        int xruns = 0;                   // xruns reportados pelo device (desde o reset)
        juce::uint64 callbackXruns = 0;  // lacunas de callback (hostTime) desde o reset
        juce::uint64 dropouts = 0;       // blocos perdidos na gravação (fila/lock/entrada)
        bool recording = false;
        double silenceSeconds = 0.0;          // silêncio contínuo atual (gravando)
        double longestSilenceSeconds = 0.0;   // maior silêncio contínuo (gravando)
        double totalSilentSeconds = 0.0;      // soma do silêncio (gravando)
        double recordedSeconds = 0.0;         // tempo gravado neste take
        bool hasTelemetry = false;

        // Driver + callback podem relatar o mesmo evento; usa o maior para
        // não contar em dobro. O contador de callback é limitado a int.
        int effectiveXruns() const
        {
            const int cb = (int) juce::jmin<juce::uint64> ((juce::uint64) 1000000000, callbackXruns);
            return juce::jmax (juce::jmax (0, xruns), cb);
        }
    };

    inline juce::String audioWarningText (const AudioHealth& h, int bufferSize)
    {
        const int xruns = h.effectiveXruns();

        if (xruns > 0 || h.dropouts > 0)
        {
            const int bigger = nextLargerBuffer (bufferSize);
            juce::String s;
            s << "Xruns: " << xruns;

            if (h.dropouts > 0)
                s << " | dropouts: " << juce::String ((juce::int64) h.dropouts);

            s << " | ";

            if (bigger > 0)
                s << "considere buffer " << bigger;
            else
                s << juce::String::fromUTF8 ("feche apps pesados e verifique a USB");

            return s;
        }

        if (h.recording && h.silenceSeconds >= kSilenceWarnSeconds)
        {
            juce::String s;
            const int sec = juce::jmax (1, (int) std::floor (h.silenceSeconds));
            s << juce::String::fromUTF8 ("Silêncio há ") << sec << " s";
            s << juce::String::fromUTF8 (" | verifique o sinal e o armamento");

            if (h.longestSilenceSeconds > h.silenceSeconds + 0.5)
                s << juce::String::fromUTF8 (" (maior ") << juce::String (h.longestSilenceSeconds, 1) << " s)";

            return s;
        }

        return {};
    }

    inline juce::String audioHealthTooltip (const AudioHealth& h)
    {
        if (! h.hasTelemetry && h.dropouts == 0 && h.callbackXruns == 0)
            return {};

        auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };
        juce::String s;
        s << "\n" << u ("Telemetria (thread de áudio, sem bloqueio): ")
          << u ("xruns driver ") << juce::jmax (0, h.xruns)
          << u (" | lacunas de callback ") << juce::String ((juce::int64) h.callbackXruns)
          << u (" | dropouts de gravação ") << juce::String ((juce::int64) h.dropouts)
          << "\n" << u ("Gravação: ") << juce::String (juce::jmax (0.0, h.recordedSeconds), 1)
          << u (" s | silêncio atual ") << juce::String (juce::jmax (0.0, h.silenceSeconds), 1)
          << u (" s | maior ") << juce::String (juce::jmax (0.0, h.longestSilenceSeconds), 1)
          << u (" s | total ") << juce::String (juce::jmax (0.0, h.totalSilentSeconds), 1)
          << " s";

        if (h.recording && h.silenceSeconds >= kSilenceWarnSeconds)
            s << "\n" << u ("Aviso: silêncio contínuo durante a gravação.");

        return s;
    }

    //==========================================================================
    // Teste de loopback: sinal de teste (PRBS curto + cauda de silêncio) e
    // correlação cruzada normalizada para achar o atraso real de ida e volta.
    //==========================================================================
    namespace Loopback
    {
        constexpr int kProbeLength = 1536;        // ~32 ms @ 48 kHz
        constexpr int kProbeBody = 1280;          // PRBS; resto e cauda de zeros
        constexpr double kMaxLagSeconds = 0.25;   // cobre 250 ms de atraso (USB + mesa + wireless)
        constexpr float kProbeAmplitude = 0.35f;
        // Limiar de confirmação. Plugins (delay/lookahead/dinâmica) degradam o
        // PRBS e a correlação cai; 20% ainda é ~2x o pior pico de ruído aleatório
        // (~9% varrendo 12000 lags), então rejeita ruído mas confirma sinal real.
        constexpr double kMinConfidence = 0.20;
        // First arrival: o atraso reportado é a PRIMEIRA chegada significativa
        // (fração do pico), não o pico mais forte. Um plugin de delay/reverb pode
        // criar ecos posteriores mais fortes que o sinal direto.
        constexpr double kFirstArrivalFraction = 0.5;

        // ------------------------------------------------------------------
        // Loopback físico (cabo XLR): configuração do diálogo, orientação de
        // roteamento na mesa e cálculo da calibração. Texto/matemática pura —
        // nenhum I/O, OSC ou alocação em thread de áudio envolvida.
        //
        // O roteamento físico (canal -> Aux/Bus/Main LR -> saída XLR) NÃO é
        // escrito via OSC: o wrapper OSC do app (MR18Osc) só tem comandos
        // verificados para fonte USB/RTN do canal, envios, faders/mutes e LR;
        // não há comando de patch de saída garantido na linha X-Air/MR18.
        // Por isso o diálogo mostra a orientação abaixo para configurar na mesa.
        // ------------------------------------------------------------------
        // ------------------------------------------------------------------
        // Seleção de IO no diálogo (canais ATIVOS do AudioDeviceManager) e
        // referência física do loopback na mesa.
        //
        // O ComboBox de saída/entrada lista TODOS os canais ativos do
        // dispositivo aberto (ex.: Out 1..Out 18, com o nome real do driver),
        // não só canais de gravação/faixa. O id do item é índice 0-based + 1.
        // ------------------------------------------------------------------
        inline juce::String outputIoLabel (int channel0Based, const juce::String& driverName)
        {
            juce::String s = juce::String::fromUTF8 ("Out ") + juce::String (channel0Based + 1);

            if (driverName.isNotEmpty())
                s << "  -  " << driverName;

            return s;
        }

        inline juce::String inputIoLabel (int channel0Based, const juce::String& driverName)
        {
            juce::String s = juce::String::fromUTF8 ("In ") + juce::String (channel0Based + 1);

            if (driverName.isNotEmpty())
                s << "  -  " << driverName;

            return s;
        }

        inline bool isValidChannelIndex (int channel0Based, int channelCount)
        {
            return channel0Based >= 0 && channel0Based < channelCount;
        }

        // Converte o id salvo do ComboBox (1..count) no índice 0-based do canal.
        // Sem seleção salva ou fora de faixa -> último canal (padrão histórico);
        // dispositivo sem canais -> -1.
        inline int channelIndexForSavedId (int savedId, int channelCount)
        {
            if (channelCount <= 0)
                return -1;

            if (savedId >= 1 && savedId <= channelCount)
                return savedId - 1;

            return channelCount - 1;
        }

        // Referência FÍSICA da saída XLR que alimenta o cabo de retorno na mesa.
        // É só documentação/preset (persistida em settings.xml): o app NÃO
        // escreve roteamento Aux/Bus/Main LR/Ch Direct via OSC.
        enum class PhysicalDestination
        {
            MainLR = 0,
            Bus1, Bus2, Bus3, Bus4, Bus5, Bus6,
            Aux1, Aux2, Aux3, Aux4, Aux5, Aux6,
            ChDirect,
            NumDestinations
        };

        constexpr int kNumPhysicalDestinations = (int) PhysicalDestination::NumDestinations;

        // Índice fora de faixa cai no padrão Main LR (0).
        inline int clampPhysicalDestination (int destIndex)
        {
            return (destIndex >= 0 && destIndex < kNumPhysicalDestinations) ? destIndex : 0;
        }

        inline juce::String physicalDestinationLabel (int destIndex)
        {
            static const char* const names[] = {
                "Main LR",
                "Bus 1", "Bus 2", "Bus 3", "Bus 4", "Bus 5", "Bus 6",
                "Aux 1", "Aux 2", "Aux 3", "Aux 4", "Aux 5", "Aux 6",
                "Ch Direct"
            };

            return juce::String::fromUTF8 (names[clampPhysicalDestination (destIndex)]);
        }

        // Id do ComboBox (índice + 1) <-> índice 0-based persistido no settings.
        inline int physicalDestinationSavedId (int destIndex)
        {
            return clampPhysicalDestination (destIndex) + 1;
        }

        inline int physicalDestinationForSavedId (int savedId)
        {
            return (savedId >= 1 && savedId <= kNumPhysicalDestinations) ? savedId - 1 : 0;
        }

        // Canal da cadeia para o modo "Incluir plugins": o probe é injetado antes
        // da cadeia do canal e sai na Output USB do MESMO número; então o canal
        // da cadeia é o próprio índice do IO de Saída quando o modo está ativo.
        inline int chainChannelForOutput (int outputChannel, bool includePlugins)
        {
            return includePlugins ? outputChannel : -1;
        }

        struct RoutingConfig
        {
            int outputChannel = -1;     // IO de Saída: índice 0-based do canal ativo do device
            int inputChannel = -1;      // Input (Return): canal USB de entrada (0-based)
            int physicalDestination = 0; // PhysicalDestination: referência XLR na mesa (só preset)
            int chainChannel = -1;      // -1 = sem plugins; >= 0 = canal cuja cadeia é medida
            int chainPluginCount = 0;   // plugins carregados no canal da cadeia
            double chainDeclaredMs = 0.0;
            bool bypassAll = false;     // bypass geral ligado (cadeia não processa)
        };

        // Calibração = parte NÃO declarada do atraso de ida e volta:
        //   medido (com plugins, se for o caso) - driver (entrada+saída) - cadeia declarada.
        // O total medido já inclui os plugins quando medido pela cadeia; a
        // cadeia declarada é descontada aqui para não ser somada duas vezes na
        // estimativa ao vivo do rodapé (que já soma a latência dos plugins).
        inline double calibrationDeltaMs (double measuredMs,
                                          int driverInputSamples,
                                          int driverOutputSamples,
                                          double chainDeclaredMs,
                                          double sampleRate)
        {
            const double driverMs = samplesToMs (juce::jmax (0, driverInputSamples)
                                                  + juce::jmax (0, driverOutputSamples), sampleRate);
            return measuredMs - driverMs - juce::jmax (0.0, chainDeclaredMs);
        }

        // Texto de destaque do resultado: deixa explícito se o TOTAL inclui plugins.
        inline juce::String totalLabel (double measuredMs, bool withChain)
        {
            return juce::String::fromUTF8 (withChain ? "TOTAL AO VIVO (com plugins): "
                                                     : "TOTAL (interface): ")
                   + formatMs (measuredMs) + " ms";
        }

        // Composição do delta de calibração, exibida abaixo do TOTAL.
        inline juce::String measurementBreakdown (double measuredMs,
                                                  int driverInputSamples,
                                                  int driverOutputSamples,
                                                  double chainDeclaredMs,
                                                  double sampleRate)
        {
            auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };
            const double driverMs = samplesToMs (juce::jmax (0, driverInputSamples)
                                                  + juce::jmax (0, driverOutputSamples), sampleRate);
            const double chainMs = juce::jmax (0.0, chainDeclaredMs);
            const double deltaMs = calibrationDeltaMs (measuredMs, driverInputSamples,
                                                       driverOutputSamples, chainMs, sampleRate);

            juce::String s;
            s << u ("Driver (in+out) ") << formatMs (driverMs)
              << u (" ms | cadeia declarada ") << formatMs (chainMs)
              << u (" ms | delta ") << (deltaMs >= 0.0 ? "+" : "-")
              << formatMs (std::abs (deltaMs)) << u (" ms");
            return s;
        }

        // Resumo curto do modo de medição (linha "Cadeia:" do diálogo).
        inline juce::String chainSummary (const RoutingConfig& c)
        {
            auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };

            if (c.chainChannel < 0)
                return u ("Cadeia: desligada — mede só interface (driver + USB) e mesa; plugins fora.");

            if (c.bypassAll)
                return u ("Bypass geral ligado: a cadeia de plugins não será processada. Desligue o bypass para medir com plugins.");

            if (c.chainPluginCount <= 0)
                return u ("Cadeia: canal ") + juce::String (c.chainChannel + 1)
                       + u (" sem plugins carregados — carregue um plugin ou desmarque \"Incluir plugins\".");

            juce::String s = u ("Cadeia: canal ") + juce::String (c.chainChannel + 1)
                             + u (" — ") + juce::String (c.chainPluginCount)
                             + u (c.chainPluginCount == 1 ? " plugin" : " plugins");

            if (c.chainDeclaredMs > 0.0)
                s << u (", +") << formatMs (c.chainDeclaredMs) << u (" ms declarados");

            s << u (" — o TOTAL medido inclui a cadeia.");
            return s;
        }

        // Orientação de roteamento na mesa (MR18/X18/XR18) exibida no diálogo.
        // Usa o Destino físico escolhido no preset (Main LR, Bus 1-6, Aux 1-6
        // ou Ch Direct) para documentar qual saída XLR alimenta o cabo. O app
        // NÃO escreve roteamento Aux/Bus/Main LR/Ch Direct via OSC (não há
        // comando garantido na linha X-Air/MR18); o usuário configura na mesa.
        inline juce::String routingGuide (const RoutingConfig& c)
        {
            auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };

            if (c.outputChannel < 0 || c.inputChannel < 0)
                return u ("Escolha IO de Saída (Output USB), Destino físico e Input (Return) para ver o roteamento na mesa.");

            const int outN = c.outputChannel + 1;
            const int inN = c.inputChannel + 1;
            const auto destName = physicalDestinationLabel (c.physicalDestination);

            juce::String g;
            g << u ("Roteamento na mesa (configure ANTES de iniciar):\n")
              << u ("1. Canal ") << outN << u (": fonte = retorno USB (RTN) da Output USB ") << outN
              << u ("; sem mute.\n")
              << u ("2. Fader/envio abertos e nenhum solo ativo em outro canal.\n");

            if (destName == "Ch Direct")
                g << u ("3. Destino físico: Ch Direct — envie o canal ") << outN
                  << u (" direto para a saída XLR escolhida (Direct Out do canal).\n");
            else if (destName.startsWith ("Bus "))
                g << u ("3. Destino físico: ") << destName << u (" — envie o canal ") << outN
                  << u (" para o ") << destName << u (" e roteie o ") << destName
                  << u (" para a saída XLR escolhida.\n");
            else if (destName.startsWith ("Aux "))
                g << u ("3. Destino físico: ") << destName << u (" — abra o envio do canal ") << outN
                  << u (" no ") << destName << u (" e roteie o ") << destName
                  << u (" para a saída XLR escolhida.\n");
            else
                g << u ("3. Destino físico: Main LR — envie o canal ") << outN
                  << u (" para o Main LR e ligue o cabo XLR na saída Main LR.\n");

            g << u ("4. Ligue o cabo XLR: saída física (") << destName
              << u (") -> entrada física (não use microfone).\n")
              << u ("5. Na mesa, envie essa entrada para a Input USB ") << inN << u (" (gravação USB).\n")
              << u ("6. O app NÃO escreve Aux/Bus/Main LR/Ch Direct via OSC: configure na mesa.\n")
              << u ("Ligação: Output USB ") << outN << u (" -> mesa (") << destName
              << u (") -> saída XLR -> cabo XLR -> entrada -> Input USB ") << inN << ".";
            return g;
        }

        inline std::vector<float> makeProbeSignal()
        {
            std::vector<float> s ((size_t) kProbeLength, 0.0f);
            std::uint32_t state = 0x9E3779B9u;

            for (int i = 0; i < kProbeBody; ++i)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                s[(size_t) i] = (state & 1u) ? kProbeAmplitude : -kProbeAmplitude;
            }

            return s;
        }

        inline int maxLagSamples (double sampleRate)
        {
            const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
            return juce::jmax (1, (int) std::llround (kMaxLagSeconds * sr));
        }

        struct DelayResult
        {
            bool valid = false;
            int delaySamples = 0;
            double delayMs = 0.0;
            double confidence = 0.0;   // correlacao normalizada no pico (0..1)
        };

        // capture[d + m] ~= probe[m] para m = 0..probeLen-1; procura d em [0, maxLag]
        // (limitado para a janela caber em capture).
        inline DelayResult findDelay (const float* probe, int probeLen,
                                      const float* capture, int captureLen,
                                      int maxLag, double sampleRate)
        {
            DelayResult r;

            if (probe == nullptr || capture == nullptr || probeLen <= 0 || captureLen <= 0 || sampleRate <= 0.0)
                return r;

            const int maxD = juce::jmin (maxLag, captureLen - probeLen);

            if (maxD < 0)
                return r;

            double probeEnergy = 0.0;

            for (int m = 0; m < probeLen; ++m)
                probeEnergy += (double) probe[m] * (double) probe[m];

            if (probeEnergy <= 1.0e-12)
                return r;

            // Correlação normalizada em todo o range de lag.
            std::vector<double> corr ((size_t) maxD + 1, 0.0);
            double best = -1.0;
            int bestD = 0;

            for (int d = 0; d <= maxD; ++d)
            {
                const float* x = capture + d;
                double dot = 0.0, energy = 0.0;

                for (int m = 0; m < probeLen; ++m)
                {
                    const double v = (double) x[m];
                    dot += (double) probe[m] * v;
                    energy += v * v;
                }

                if (energy <= 1.0e-12)
                    continue;

                const double c = dot / std::sqrt (probeEnergy * energy);
                corr[(size_t) d] = c;

                if (c > best)
                {
                    best = c;
                    bestD = d;
                }
            }

            if (best < kMinConfidence)
            {
                // Reporta o melhor pico mesmo inválido, pra UI diagnosticar
                // ("achei algo em X ms com Y%") em vez de um mudo "não detectei".
                r.delaySamples = bestD;
                r.delayMs = samplesToMs (bestD, sampleRate);
                r.confidence = (best > 0.0) ? juce::jmin (1.0, best) : 0.0;
                r.valid = false;
                return r;
            }

            // FIRST ARRIVAL: o atraso verdadeiro é a PRIMEIRA chegada
            // significativa do probe, não o pico mais forte. Vai do lag 0 até o
            // primeiro que atinge boa parte do pico (borda de chegada do sinal
            // direto); ecos posteriores mais fortes de um plugin de delay/reverb
            // são ignorados.
            const double threshold = best * kFirstArrivalFraction;
            int firstD = bestD;

            for (int d = 0; d <= bestD; ++d)
                if (corr[(size_t) d] >= threshold)
                {
                    firstD = d;
                    break;
                }

            r.valid = true;
            r.delaySamples = firstD;
            r.delayMs = samplesToMs (firstD, sampleRate);
            r.confidence = juce::jmin (1.0, best);
            return r;
        }
    }
}
