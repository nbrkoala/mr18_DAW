#pragma once

#include "Session.h"
#include <juce_osc/juce_osc.h>

// Procura mesas X Air / XR / MR na rede local: manda um "/xinfo" por broadcast
// (porta 10024) a cada 2 segundos e escuta as respostas.
class MR18Finder : private OSCReceiver::Listener<OSCReceiver::MessageLoopCallback>,
                   private Timer
{
public:
    struct Found
    {
        String ip, name, model;
    };

    std::function<void (const Found&)> onFound;

    ~MR18Finder() override
    {
        onFound = nullptr;
        stop();
    }

    bool isRunning() const { return running; }

    void start()
    {
        if (running)
            return;

        socket = std::make_unique<DatagramSocket> (true);   // true: permite broadcast

        if (! socket->bindToPort (0) || ! receiver.connectToSocket (*socket))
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

private:
    void timerCallback() override { sendProbe(); }

    // Mensagem OSC "/xinfo" sem argumentos, já nos bytes que a mesa espera.
    void sendProbe()
    {
        if (socket == nullptr)
            return;

        static const char probe[12] = { '/', 'x', 'i', 'n', 'f', 'o', 0, 0, ',', 0, 0, 0 };

        StringArray targets ("255.255.255.255");

        Array<IPAddress> all;
        IPAddress::findAllAddresses (all);

        for (auto& a : all)
            if (! a.isIPv6 && a.address[0] != 127)
                targets.addIfNotAlreadyThere (String (a.address[0]) + "." + String (a.address[1]) + "."
                                                + String (a.address[2]) + ".255");

        for (auto& t : targets)
            socket->write (t, 10024, probe, 12);
    }

    void oscMessageReceived (const OSCMessage& m) override
    {
        if (m.getAddressPattern().toString() != "/xinfo" || m.size() < 1 || ! m[0].isString())
            return;

        Found f;
        f.ip = m[0].getString();

        if (m.size() > 1 && m[1].isString()) f.name = m[1].getString();
        if (m.size() > 2 && m[2].isString()) f.model = m[2].getString();

        if (f.ip.isNotEmpty() && onFound)
            onFound (f);
    }

    std::unique_ptr<DatagramSocket> socket;
    OSCReceiver receiver;
    bool running = false;
};
