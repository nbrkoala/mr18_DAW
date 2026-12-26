#pragma once

#include "ConsoleProfile.h"
#include <juce_osc/juce_osc.h>
#include <functional>
#include <utility>
#include <vector>

// Descobre consoles digitais na rede local: envia "/xinfo" por broadcast nas
// portas conhecidas (X-Air 10024, X32 10023) e escuta as respostas. Cada
// resposta é casada com um ConsoleProfile pelo modelo reportado pela mesa.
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
        juce::String ip, name, model;
        int port = 0;
        const ConsoleProfile* profile = nullptr;   // nullptr = console desconhecido
    };

    std::function<void (const Found&)> onFound;

    explicit ConsoleDiscovery (int bindPortIn = 0) : bindPort (bindPortIn)
    {
        for (const auto& p : knownConsoleProfiles())
            probePorts.push_back (p.udpPort);
    }

    ~ConsoleDiscovery() override
    {
        onFound = nullptr;
        stop();
    }

    bool isRunning() const { return running; }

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
    // Layout da resposta X-Air: m[0]=ip, m[1]=nome, m[2]=modelo.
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
