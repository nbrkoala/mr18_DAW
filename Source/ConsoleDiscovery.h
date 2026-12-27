#pragma once

#include "ConsoleProfile.h"
#include <juce_osc/juce_osc.h>
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

// Descobre consoles digitais na rede local: envia "/xinfo" por broadcast nas
// portas conhecidas (X-Air 10024, X32 10023, WING 2222) e escuta as respostas.
// Cada resposta é casada com um ConsoleProfile pelo modelo reportado pela mesa.
//
// Perfis experimentais/somente-leitura (X32/M32, WING, Soundcraft) são apenas
// identificados: a descoberta nunca envia escrita de controle para eles.
// Perfis sem porta OSC mapeada (Soundcraft Ui via HTTP/WebSocket, udpPort 0)
// não entram na varredura /xinfo, mas continuam casando por modelo.
//
// O parse/casa do perfil (parseFound) e a deduplicação (addUniqueFound) são
// funções puras: testáveis sem rede (tests/ConsoleDiscoveryTests.cpp). O
// soquete reproduz o padrão já validado do antigo MR18Finder.
class ConsoleDiscovery : private juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>,
                         private juce::Timer
{
public:
    struct Found
    {
        juce::String ip, name, model, firmware;
        int port = 0;
        const ConsoleProfile* profile = nullptr;   // nullptr = console desconhecido

        bool controlSupported() const { return profile != nullptr && profile->canControl(); }
        bool isExperimental() const { return profile != nullptr && profile->isExperimental(); }
        bool isReadOnly() const { return profile != nullptr && profile->isReadOnly(); }
        int busCount() const { return profile != nullptr ? profile->busCount : 0; }
        int usbRouteCount() const { return profile != nullptr ? profile->usbRouteCount : 0; }
        bool supportsPosTap() const { return profile != nullptr && profile->supportsPosTap(); }
    };

    std::function<void (const Found&)> onFound;

    // includeExperimental = true mantém o comportamento histórico de sondar
    // também as portas de perfis ainda não validados (ex.: 10023 do X32);
    // false restringe a varredura às portas dos perfis estáveis.
    explicit ConsoleDiscovery (int bindPortIn = 0, bool includeExperimental = true)
        : bindPort (bindPortIn),
          probePorts (probePortsForProfiles (includeExperimental))
    {
    }

    ~ConsoleDiscovery() override
    {
        onFound = nullptr;
        stop();
    }

    bool isRunning() const { return running; }
    const std::vector<int>& getProbePorts() const { return probePorts; }

    // Portas únicas (> 0) dos perfis conhecidos, na ordem do registry. Puro.
    static std::vector<int> probePortsForProfiles (bool includeExperimental = true)
    {
        std::vector<int> ports;

        for (const auto& p : knownConsoleProfiles())
        {
            if (p.udpPort <= 0)
                continue;

            if (p.experimental && ! includeExperimental)
                continue;

            if (std::find (ports.begin(), ports.end(), p.udpPort) == ports.end())
                ports.push_back (p.udpPort);
        }

        return ports;
    }

    // Resumo das capacidades do console encontrado (perfil) ou aviso de
    // console desconhecido. Puro, para UI e testes.
    static juce::String capabilitySummary (const Found& f)
    {
        return f.profile != nullptr ? f.profile->capabilitySummary()
                                    : juce::String::fromUTF8 ("Console desconhecido (sem perfil)");
    }

    // Alvos unicast adicionais (ex.: o último IP salvo nas configurações).
    void addProbeTarget (const juce::String& ip, int port)
    {
        if (ip.isEmpty() || port <= 0)
            return;

        probeTargets.emplace_back (ip, port);
    }

    void start()
    {
        if (running)
            return;

        socket = std::make_unique<juce::DatagramSocket> (true);   // true: permite broadcast

        if (! socket->bindToPort (bindPort)
             || ! receiver.connectToSocket (*socket))
        {
            socket.reset();
            return;
        }

        receiver.addListener (this);
        running = true;
        sendProbe();
        startTimer (2000);
    }

    void stop()
    {
        stopTimer();

        if (running)
        {
            receiver.removeListener (this);
            receiver.disconnect();
        }

        socket.reset();
        running = false;
    }

    // Casa uma resposta /xinfo com um perfil. Puro: testável sem soquete.
    // Layout da resposta X-Air: m[0]=ip, m[1]=nome, m[2]=modelo,
    // m[3]=firmware (opcional; alguns firmwares omitem o 4º argumento).
    static Found parseFound (const juce::OSCMessage& m)
    {
        Found f;

        if (m.size() < 1 || ! m[0].isString())
            return f;   // sem ip não dá para conectar

        f.ip = m[0].getString();

        if (m.size() > 1 && m[1].isString())
            f.name = m[1].getString();

        if (m.size() > 2 && m[2].isString())
            f.model = m[2].getString();

        if (m.size() > 3 && m[3].isString())
            f.firmware = m[3].getString();

        f.profile = profileForModel (f.model);
        f.port = f.profile != nullptr ? f.profile->udpPort : 0;

        return f;
    }

    // Entrega uma mensagem recebida. Usada pelo listener de rede e pelos
    // testes (alimentando o parser sem soquete nem message manager).
    void processMessage (const juce::OSCMessage& m)
    {
        if (m.getAddressPattern().toString() != "/xinfo")
            return;

        auto f = parseFound (m);

        if (f.ip.isNotEmpty() && onFound)
            onFound (f);
    }

    // Mantém a lista sem duplicatas (mesmo ip+porta). Devolve true se adicionou.
    static bool addUniqueFound (std::vector<Found>& list, const Found& f)
    {
        for (const auto& e : list)
            if (e.ip == f.ip && e.port == f.port)
                return false;

        list.push_back (f);
        return true;
    }

private:
    void oscMessageReceived (const juce::OSCMessage& m) override { processMessage (m); }
    void timerCallback() override { sendProbe(); }

    // Mensagem OSC "/xinfo" sem argumentos, já nos bytes que a mesa espera.
    void sendProbe()
    {
        if (socket == nullptr)
            return;

        static const char probe[12] = { '/', 'x', 'i', 'n', 'f', 'o', 0, 0, ',', 0, 0, 0 };

        juce::StringArray targets ("255.255.255.255");

        juce::Array<juce::IPAddress> all;
        juce::IPAddress::findAllAddresses (all);

        for (auto& a : all)
            if (! a.isIPv6 && a.address[0] != 127)
                targets.addIfNotAlreadyThere (juce::String (a.address[0]) + "." + juce::String (a.address[1]) + "."
                                              + juce::String (a.address[2]) + ".255");

        for (auto& t : targets)
            for (int port : probePorts)
                if (port > 0)
                    socket->write (t, port, probe, 12);

        for (auto& tgt : probeTargets)
            socket->write (tgt.first, tgt.second, probe, 12);
    }

    int bindPort;
    std::vector<int> probePorts;
    std::vector<std::pair<juce::String, int>> probeTargets;
    std::unique_ptr<juce::DatagramSocket> socket;
    juce::OSCReceiver receiver;
    bool running = false;
};
