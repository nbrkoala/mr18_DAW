#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>

#include "Session.h"
#include "XAirRoutingModel.h"   // endereços /routing/... + /ch/NN/config/... (camada pura)
#include <juce_osc/juce_osc.h>

// Endereço OSC para trocar a fonte do canal entre a entrada física e o retorno USB.
// Confira na documentação OSC da X Air se a troca não funcionar na sua mesa.
static const char* kSourceAddressFormat = "/ch/%02d/preamp/rtnsw";

// Fala com a MR18 pela rede (UDP, porta 10024).
// Mantém a assinatura /xremote ativa para a mesa avisar quando alguém mexe nela.
class MR18Osc : private OSCReceiver::Listener<OSCReceiver::MessageLoopCallback>,
                private Timer
{
public:
    explicit MR18Osc (Session& s) : session (s)
    {
        busVolumes.fill (0.75f);   // sobrescrito por /bus/N/mix/fader quando a mesa responde

        for (auto& row : channelSendOn)
            row.fill (true);
    }

    ~MR18Osc() override
    {
        onLog = nullptr;
        onConnectionLost = nullptr;
        disconnect();
    }

    std::function<void (const String&)> onLog;

    // Chamado quando a mesa para de responder (0.3.1).
    std::function<void()> onConnectionLost;

    bool isActive() const    { return active; }
    bool hasTimedOut() const { return timedOut; }

    // ---------------- Personal monitoring / X-Air Bus readback ----------------
    // Targets 1..6 = Bus1..Bus6; targets 7..10 = FX 1..4 (Fader Flip).
    // Catálogo X-Air (xr18): "Sends 07-10 are the FX buses" e /fxsend/1..4
    // expõem mix/fader + mix/on + config/name (todos rw).
    static constexpr int kMonitorTargets = 10;

    // X-Air verified OSC scheme (XAir scene + readback against MR18):
    //   /ch/NN/mix/MM/level  (NN channel 1..18; MM send 01..10: 01..06 = Bus 1..6,
    //                         07..10 = FX 1..4; float normalized 0..1)
    //   /bus/N/mix/fader     (N bus 1..6; float normalized X-Air level 0..1)
    //   /bus/N/config/name   (N bus 1..6; string real name)
    //   /fxsend/N/mix/fader  (N FX 1..4; float normalized X-Air level 0..1)
    //   /fxsend/N/config/name(N FX 1..4; string real name)
    void sendChannelMonitorSend (int ch, int targetOneBased, float value)
    {
        const int source = juce::jlimit (0, kNumChannels - 1, ch);
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        const String mix = String (target).paddedLeft ('0', 2);
        OSCMessage m (OSCAddressPattern (path (source, "mix/" + mix + "/level")));
        m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));
        send (m);
    }

    // Liga/desliga o envio do canal para o Bus/AUX: /ch/NN/mix/MM/on (1 = ligado).
    void sendChannelSendOn (int ch, int targetOneBased, bool on)
    {
        const int source = juce::jlimit (0, kNumChannels - 1, ch);
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        const String mix = String (target).paddedLeft ('0', 2);
        OSCMessage m (OSCAddressPattern (path (source, "mix/" + mix + "/on")));
        m.addInt32 (on ? 1 : 0);
        send (m);
    }

    // Endereço cru de parâmetro de canal (ex.: "preamp/trim", "dyn/hold").
    void sendRawChannelParam (int ch, const String& tail, float value)
    {
        OSCMessage m (OSCAddressPattern (path (ch, tail)));
        m.addFloat32 (value);
        send (m);
    }

    void setChannelSendOn (int ch, int targetOneBased, bool on)
    {
        if (ch < 0 || ch >= kNumChannels)
            return;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        channelSendOn[(size_t) (target - 1)][(size_t) ch] = on;
        sendChannelSendOn (ch, target, on);
    }

    bool getChannelSendOn (int ch, int targetOneBased) const
    {
        if (ch < 0 || ch >= kNumChannels)
            return true;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased) - 1;
        return channelSendOn[(size_t) target][(size_t) ch];
    }

    void setBusMuted (int busZeroBased, bool muted)
    {
        const int bus = juce::jlimit (0, kMonitorTargets - 1, busZeroBased);
        busMuted[(size_t) bus] = muted;
        sendBusMute (bus, muted);
    }

    bool getBusMuted (int busZeroBased) const
    {
        return busMuted[(size_t) juce::jlimit (0, kMonitorTargets - 1, busZeroBased)];
    }

    void sendMonitorBusVolume (int targetOneBased, float value)
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        juce::String address;

        if (target <= 6)
            address = "/bus/" + String (target) + "/mix/fader";
        else
            address = "/fxsend/" + String (target - 6) + "/mix/fader";

        OSCMessage m ((OSCAddressPattern (address)));
        m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));
        send (m);
    }

    // Atualiza o valor exibido na UI e manda o fader do Bus para a mesa.
    void setMonitorBusVolume (int targetOneBased, float value)
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased) - 1;
        busVolumes[(size_t) target] = juce::jlimit (0.0f, 1.0f, value);
        sendMonitorBusVolume (targetOneBased, value);
    }

    void queryMonitorBus (int targetOneBased)
    {
        if (! active)
            return;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        const String mix = String (target).paddedLeft ('0', 2);

        if (target <= 6)
        {
            const String targetToken = String (target);
            sendQuery ("/bus/" + targetToken + "/config/name");
            sendQuery ("/bus/" + targetToken + "/mix/fader");
        }
        else
        {
            const String fx = String (target - 6);
            sendQuery ("/fxsend/" + fx + "/config/name");
            sendQuery ("/fxsend/" + fx + "/mix/fader");
        }

        for (int ch = 0; ch < kNumChannels; ++ch)
            sendQuery (path (ch, "mix/" + mix + "/level"));
    }

    void queryMonitorBusNames()
    {
        if (! active)
            return;

        for (int bus = 1; bus <= 6; ++bus)
            sendQuery ("/bus/" + String (bus) + "/config/name");

        for (int fx = 1; fx <= 4; ++fx)
            sendQuery ("/fxsend/" + String (fx) + "/config/name");
    }

    // ---------------- Fader Flip / Sends-on-Faders (Mixer) ----------------
    // Mute do alvo de monitoramento: Bus 1..6 -> /bus/N/mix/on; FX 1..4 ->
    // /fxsend/N/mix/on (ambos rw no catálogo X-Air). Atualiza o estado local.
    void setMonitorTargetMuted (int targetOneBased, bool muted)
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        busMuted[(size_t) (target - 1)] = muted;

        if (target <= 6)
            sendBusMute (target - 1, muted);
        else
            sendFxSendMute (target - 7, muted);
    }

    bool getMonitorTargetMuted (int targetOneBased) const
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        return busMuted[(size_t) (target - 1)];
    }

    // Ao trocar o alvo do Fader Flip, enfileira a leitura de nome + fader do
    // destino e dos 18 envios de canal (mix/01..10). A fila é drenada no
    // timerCallback (message thread) — nunca na audio thread.
    void requestFaderFlipReadback (int targetOneBased)
    {
        if (! active)
            return;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        const String mix = String (target).paddedLeft ('0', 2);

        flipPending.clear();
        flipPendingPos = 0;

        if (target <= 6)
        {
            flipPending.push_back ("/bus/" + String (target) + "/config/name");
            flipPending.push_back ("/bus/" + String (target) + "/mix/fader");
            flipPending.push_back ("/bus/" + String (target) + "/mix/on");
        }
        else
        {
            const String fx = String (target - 6);
            flipPending.push_back ("/fxsend/" + fx + "/config/name");
            flipPending.push_back ("/fxsend/" + fx + "/mix/fader");
            flipPending.push_back ("/fxsend/" + fx + "/mix/on");
        }

        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            flipPending.push_back (path (ch, "mix/" + mix + "/level"));
            flipPending.push_back (path (ch, "mix/" + mix + "/on"));
        }
    }

    float getChannelMonitorSendLevel (int ch, int targetOneBased) const
    {
        if (ch < 0 || ch >= kNumChannels)
            return 0.0f;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased) - 1;
        return channelSendLevels[(size_t) target][(size_t) ch];
    }

    float getMonitorBusVolume (int targetOneBased) const
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased) - 1;
        return busVolumes[(size_t) target];
    }

    String getMonitorBusName (int targetOneBased) const
    {
        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased) - 1;
        return busNames[(size_t) target];
    }

    bool connect (const String& ip)
    {
        disconnect();

        socket = std::make_unique<DatagramSocket> (false);

        if (! socket->bindToPort (0)
             || ! sender.connectToSocket (*socket, ip, 10024))
        {
            socket.reset();
            return false;
        }

        if (! receiver.connectToSocket (*socket))
        {
            sender.disconnect();
            socket.reset();
            return false;
        }

        receiver.addListener (this);
        active = true;
        timedOut = false;
        connectionLostFired = false;
        ticks = 0;
        ticksSinceReply = 0;
        queryIndex = 0;
        sendQuery ("/xinfo");
        startTimer (50);

        // Estado do master LR (posição real do fader).
        sendQuery ("/lr/mix/fader");
        sendQuery ("/lr/mix/on");

        // Nomes dos 6 buses (+ FX) para os envios do mixer.
        queryMonitorBusNames();

        // Estado real dos 6 buses (fader + mute).
        for (int bus = 1; bus <= 6; ++bus)
        {
            sendQuery ("/bus/" + String (bus) + "/mix/fader");
            sendQuery ("/bus/" + String (bus) + "/mix/on");
        }

        // Reaplica a fonte USB/ANL de cada canal: o que foi decidido enquanto
        // o link estava caído pode não ter chegado à mesa (send() descarta
        // quando !active, e o estado local já tinha mudado).
        for (int i = 0; i < kNumChannels; ++i)
            sendUsbSource (i, session[i].usb);
        session.sendChangeMessage();
        return true;
    }

    void disconnect()
    {
        stopTimer();

        if (active)
        {
            receiver.removeListener (this);
            receiver.disconnect();
            sender.disconnect();
        }

        socket.reset();
        active = false;
        timedOut = false;
        pending.clear();
        pendingPos = 0;

        // Filas/last-read de roteamento e Fader Flip não sobrevivem à queda:
        // ao reconectar o painel precisa de leitura nova da mesa.
        routingPending.clear();
        routingPendingPos = 0;
        flipPending.clear();
        flipPendingPos = 0;
        routingValues.clear();

        setConnected (false);
    }

    void sendFader (int ch, float value)
    {
        OSCMessage m (OSCAddressPattern (path (ch, "mix/fader")));
        m.addFloat32 (value);
        send (m);
    }

    void sendMute (int ch, bool muted)
    {
        OSCMessage m (OSCAddressPattern (path (ch, "mix/on")));
        m.addInt32 (muted ? 0 : 1);   // na X Air, "on" = 1 significa canal ligado (sem mute)
        send (m);
    }

    // Fader principal (Main LR), escala normalizada da X Air (0..1; 0.75 = 0 dB).
    void sendMainFader (float value)
    {
        OSCMessage m (OSCAddressPattern ("/lr/mix/fader"));
        m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));
        send (m);
    }

    // Mute do Main LR (mesmo esquema do canal: "on" = 1 significa sem mute).
    void sendMainMute (bool muted)
    {
        OSCMessage m (OSCAddressPattern ("/lr/mix/on"));
        m.addInt32 (muted ? 0 : 1);
        send (m);
    }

    void setMainMuted (bool muted) { mainMuted = muted; }

    // Pan do canal (0..1, 0.5 = centro). Endereço a validar na mesa: se ela
    // ignorar, o valor continua guardado na Session para a UI.
    void sendPan (int ch, float value)
    {
        OSCMessage m (OSCAddressPattern (path (ch, "mix/pan")));
        m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));
        send (m);
    }

    // Atualiza o envio exibido na UI e manda o valor para a mesa.
    void setChannelMonitorSendLevel (int ch, int targetOneBased, float value)
    {
        if (ch < 0 || ch >= kNumChannels)
            return;

        const int target = juce::jlimit (1, kMonitorTargets, targetOneBased);
        channelSendLevels[(size_t) (target - 1)][(size_t) ch] = juce::jlimit (0.0f, 1.0f, value);
        sendChannelMonitorSend (ch, target, value);
    }

    // Grupo de mute NATIVO (X Air `Parameters.txt`): /config/mute/1..4 i 0-1
    void sendMuteGroup (int group, bool on)
    {
        OSCMessage m (OSCAddressPattern ("/config/mute/" + String (juce::jlimit (1, 4, group + 1))));
        m.addInt32 (on ? 1 : 0);   // Mutegroup Off=0/On=1
        send (m);
    }

    // Bus mute (X Air /bus/N/mix/on)
    void sendBusMute (int bus, bool muted)
    {
        OSCMessage m (OSCAddressPattern ("/bus/" + String (juce::jlimit (1, 6, bus + 1)) + "/mix/on"));
        m.addInt32 (muted ? 0 : 1);
        send (m);
    }
    // FX send mute (/fxsend/N/mix/on). FX em si /fx/N não tem mute.
    void sendFxSendMute (int fxsend, bool muted)
    {
        OSCMessage m (OSCAddressPattern ("/fxsend/" + String (juce::jlimit (1, 4, fxsend + 1)) + "/mix/on"));
        m.addInt32 (muted ? 0 : 1);
        send (m);
    }
    // DCA (/dca/N/on) Off=0/On=1. NOTA X Air: DCA "on" inverso? verificar mesa.
    void sendDcaOn (int dca, bool on)
    {
        OSCMessage m (OSCAddressPattern ("/dca/" + String (juce::jlimit (1, 4, dca + 1)) + "/on"));
        m.addInt32 (on ? 1 : 0);
        send (m);
    }

    // Membership canal -> mutegroup bitmask `%0000`. (bit order não verificado na mesa!)
    void sendMuteGroupAssign (int ch, int mask)
    {
        OSCMessage m (OSCAddressPattern (path (ch, "grp/mute")));
        m.addInt32 (mask);
        send (m);
    }

    void sendSolo (int ch, bool on)
    {
        // MR18/X-Air verificado na mesa real (fw 1.26): solo por canal e
        // /-stat/solosw/NN. A mesa so aceita a escrita como FLOAT (1.0/0.0);
        // como int ela ignora em silencio. (/ch/NN/solo nao existe.)
        const int c = juce::jlimit (0, kNumChannels - 1, ch);
        const OSCAddressPattern addr ("/-stat/solosw/" + String (c + 1).paddedLeft ('0', 2));

        OSCMessage mf (addr);
        mf.addFloat32 (on ? 1.0f : 0.0f);
        send (mf);

        OSCMessage mi (addr);
        mi.addInt32 (on ? 1 : 0);   // reforco p/ firmware que aceite int (mesmo valor, inofensivo)
        send (mi);
    }

    void sendName (int ch, const String& name)
    {
        OSCMessage m (OSCAddressPattern (path (ch, "config/name")));
        m.addString (name.substring (0, 12));
        send (m);
    }

    void sendUsbSource (int ch, bool usb)
    {
        OSCMessage m (OSCAddressPattern (String::formatted (String (kSourceAddressFormat), ch + 1)));
        m.addInt32 (usb ? 1 : 0);
        send (m);
    }

    // ---------------- Roteamento In/Out (X-Air / MR18) ----------------
    // Somente endereços REAIS e documentados (ver XAirRoutingModel.h):
    // /routing/{usb,p16,aux,main}/NN/{src,pos} e /ch/NN/config/{insrc,rtnsrc}.
    // `value` é o índice do enum enviado à mesa (o modelo valida linha/coluna).
    // Inteiros: a tabela do protocolo marca esses caminhos como `type: i`.
    static String nn (int index0Based)
    {
        return String (index0Based + 1).paddedLeft ('0', 2);
    }

    void sendRoutingInt (const String& address, int value)
    {
        const OSCAddressPattern pattern (address);   // evita most-vexing-parse
        OSCMessage m (pattern);
        m.addInt32 (value);
        send (m);
    }

    // Input: fonte do canal (enum insrc). Sem pos (tap local/referência).
    void sendChannelInputSource (int ch0, int insrc)
    {
        sendRoutingInt ("/ch/" + nn (ch0) + "/config/insrc", insrc);
    }

    // USB Returns: qual retorno USB mono alimenta o canal (enum usbmono).
    void sendChannelReturnSource (int ch0, int rtnsrc)
    {
        sendRoutingInt ("/ch/" + nn (ch0) + "/config/rtnsrc", rtnsrc);
    }

    // USB Sends: origem + tap (enum routingsrc / routetap).
    void sendUsbSendSource (int out0, int src) { sendRoutingInt ("/routing/usb/"  + nn (out0) + "/src", src); }
    void sendUsbSendTap    (int out0, int tap) { sendRoutingInt ("/routing/usb/"  + nn (out0) + "/pos", tap); }

    // Ultranet (P16): origem + tap (enum p16src / routetap).
    void sendP16Source (int p160, int src) { sendRoutingInt ("/routing/p16/" + nn (p160) + "/src", src); }
    void sendP16Tap    (int p160, int tap) { sendRoutingInt ("/routing/p16/" + nn (p160) + "/pos", tap); }

    // Aux Out: origem + tap (enum p16src / routetap).
    void sendAuxOutSource (int aux0, int src) { sendRoutingInt ("/routing/aux/" + nn (aux0) + "/src", src); }
    void sendAuxOutTap    (int aux0, int tap) { sendRoutingInt ("/routing/aux/" + nn (aux0) + "/pos", tap); }

    // Main Out: origem (enum mainsrc). Sem pos (tap local/referência).
    void sendMainOutSource (int main0, int src) { sendRoutingInt ("/routing/main/" + nn (main0) + "/src", src); }

    // Pede à mesa o estado atual de todo o roteamento In/Out (lê de volta via
    // routingValues). Enfileira num pump dedicado (não conflita com a fila de
    // parâmetros de canal). Chamado pela mensagem thread, ao abrir o painel.
    void requestRoutingState()
    {
        if (! active)
            return;

        routingPending.clear();
        routingPendingPos = 0;

        using namespace XAirRouting;

        for (int tab = 0; tab < kNumTabs; ++tab)
        {
            const int rows = rowCountForTab (tab);

            for (int row = 0; row < rows; ++row)
            {
                if (const auto src = sourceAddress (tab, row); src.isNotEmpty())
                    routingPending.push_back (src);

                if (tabHasTap (tab))
                    if (const auto tap = tapAddress (tab, row); tap.isNotEmpty())
                        routingPending.push_back (tap);
            }
        }
    }

    // Último valor lido de um endereço de roteamento (true se a mesa respondeu).
    bool getRoutingValue (const String& address, int& out) const
    {
        const auto it = routingValues.find (address);

        if (it == routingValues.end())
            return false;

        out = it->second;
        return true;
    }

    bool hasRoutingValues() const   { return ! routingValues.empty(); }
    void clearRoutingValues()       { routingValues.clear(); }

    // Envia um parâmetro do canal (ganho, gate, compressor, EQ...) em valor real.
    void sendParam (int ch, int id, double value)
    {
        const auto& d = paramDef (id);

        if (d.headamp && ch >= 16)
            return;   // canais 17/18 Aux; sem pré-amplificador; único estéreo

        OSCMessage m (OSCAddressPattern (paramAddress (ch, id)));

        if (d.conv == Conv::Int)
            m.addInt32 ((int) std::lround (value));
        else
            m.addFloat32 (toOsc01 (d, value));

        send (m);

        // SET de phantom: a confirmação de hardware deixa de valer até a mesa
        // responder de novo (o valor passa a ser "último enviado/cacheado").
        if (id == pPhantom)
            phantomReadback.erase (ch);
    }

    // -----------------------------------------------------------------------
    // +48V (phantom) — sincronia honesta com a mesa:
    //  - requestPhantomState(): LEITURA (/headamp/NN/phantom via query OSC,
    //    mesmo mecanismo de readback do /xremote). NUNCA envia SET automático.
    //  - phantomReadback: valor confirmado pela mesa (push/leitura recebida em
    //    oscMessageReceived). SendParam do próprio app INVALIDA a confirmação
    //    até a mesa responder de novo (o que foi enviado vira apenas
    //    "último valor enviado/cacheado").
    //  - phantomState(): estado conhecido com flag de confirmação de hardware.
    // -----------------------------------------------------------------------
    void requestPhantomState (int ch)
    {
        if (ch < 0 || ch >= 16)
            return;   // canais 17/18 Aux: sem pré-amplificador

        phantomPending.push_back ("/headamp/" + String (ch + 1).paddedLeft ('0', 2) + "/phantom");
    }

    bool phantomState (int ch, bool& outOn, bool& outConfirmed) const
    {
        outOn = false;
        outConfirmed = false;

        if (ch < 0 || ch >= kNumChannels)
            return false;

        if (const auto it = phantomReadback.find (ch); it != phantomReadback.end())
        {
            outOn = it->second;
            outConfirmed = true;   // readback confirmado pelo firmware
            return true;
        }

        // Sem readback do firmware: último valor enviado/cacheado na sessão
        // (confirmado continua false — não é confirmação de hardware).
        outOn = session[ch].p[(size_t) pPhantom] > 0.5;
        return true;
    }

    // -----------------------------------------------------------------------
    // Slot de FX — aplicação DIRETA do AutoEQ na MR18 (catálogo OSC X-Air
    // verificado em hardware XR18 fw 1.26, mesma família X-Air/MR18):
    //   /fx/N/type · /fx/N/par/NN · /lr/insert/{sel,on} · /bus/N/insert/{sel,on}
    // UDP é fire-and-forget (sem ACK por pacote): sendFxSet devolve false
    // quando o OSC está inativo — a janela registra o endereço EXATO falho no
    // badge de status (nunca finge sucesso).
    // -----------------------------------------------------------------------
    bool sendFxSet (const String& address, float value, bool asInt)
    {
        if (! active)
            return false;

        OSCMessage m { OSCAddressPattern (address) };

        if (asInt)
            m.addInt32 ((int) std::lround (value));
        else
            m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));   // par GEQ 0..1 (flat 0.5)

        send (m);
        return true;
    }

    // Pede o readback do estado do slot FX (tipo + N pars + insert do alvo):
    // alimenta o snapshot de Restore e a confirmação do tipo após Aplicar.
    void requestFxState (int fxSlotOneBased, int bandParCount, int targetBusIndex)
    {
        const String slot = String (juce::jlimit (1, 4, fxSlotOneBased));

        fxPending.push_back ("/fx/" + slot + "/type");

        for (int p = 1; p <= juce::jlimit (1, 64, bandParCount); ++p)
            fxPending.push_back ("/fx/" + slot + "/par/" + String (p).paddedLeft ('0', 2));

        if (targetBusIndex < 0)
        {
            fxPending.push_back ("/lr/insert/sel");
            fxPending.push_back ("/lr/insert/on");
        }
        else
        {
            const String bus = String (juce::jlimit (1, 6, targetBusIndex + 1));
            fxPending.push_back ("/bus/" + bus + "/insert/sel");
            fxPending.push_back ("/bus/" + bus + "/insert/on");
        }
    }

    // Valor de readback em cache (true somente quando a mesa respondeu).
    bool getFxValue (const String& address, float& out) const
    {
        const auto it = fxValues.find (address);

        if (it == fxValues.end())
            return false;

        out = it->second;
        return true;
    }

    // -----------------------------------------------------------------------
    // EQ NATIVO das saídas (Main LR / Bus 1–6) — destino PRINCIPAL do AutoEQ.
    // Endereços confirmados por sonda em hardware (MR18V2 fw 1.26):
    //   /lr/eq/{on,mode} · /lr/geq/{banda} · /lr/insert/on
    //   /bus/N/eq/{on,mode} · /bus/N/geq/{banda} · /bus/N/insert/on
    // GEQ banda: float 0..1 = -15..+15 dB (passo 0,5 dB). eq/on, eq/mode e
    // insert/on: int. UDP é fire-and-forget: sendEqSet devolve false com OSC
    // inativo; a leitura usa fila COM REENVIO (tolerância a perda UDP — a sonda
    // viu /bus/1/eq/on sumir numa janela de 1 s).
    // -----------------------------------------------------------------------
    bool sendEqSet (const String& address, float value, bool asInt)
    {
        if (! active)
            return false;

        OSCMessage m { OSCAddressPattern (address) };

        if (asInt)
            m.addInt32 ((int) std::lround (value));
        else
            m.addFloat32 (juce::jlimit (0.0f, 1.0f, value));   // geq 0..1

        // Apaga o cache deste endereço: um readback antigo nunca confirma uma
        // escrita nova (a janela só confia em valor lido DEPOIS do write).
        outputEqValues.erase (address);

        send (m);
        return true;
    }

    // Pede o readback completo do EQ nativo de uma saída (eq/on + eq/mode +
    // 31 bandas + insert/on = 34 endereços). Limpa o cache desses endereços
    // antes, enfileira com reenvio (até kOutputEqMaxRetries vezes).
    void requestOutputEqState (int busIndex)
    {
        const String prefix = busIndex < 0 ? "/lr"
                                           : "/bus/" + String (juce::jlimit (0, 5, busIndex) + 1);

        outputEqPending.clear();
        outputEqDrainIdx = 0;

        auto addAddr = [&] (const String& a)
        {
            outputEqValues.erase (a);                 // nunca confirmar com valor velho
            outputEqPending.push_back ({ a, 0 });
        };

        addAddr (prefix + "/eq/on");
        addAddr (prefix + "/eq/mode");
        for (int b = 0; b < 31; ++b)
            addAddr (prefix + "/geq/" + outputEqGeqSuffix (b));
        addAddr (prefix + "/insert/on");
    }

    // Valor de readback do EQ nativo em cache (true = a mesa respondeu).
    bool getOutputEqValue (const String& address, float& out) const
    {
        const auto it = outputEqValues.find (address);

        if (it == outputEqValues.end())
            return false;

        out = it->second;
        return true;
    }

    // Modelo/firmware/nome da mesa (parseados do /xinfo). Usado para BLOQUEAR
    // o destino nativo em consola X32/M32 (protocolo OSC diferente).
    String getConsoleModel() const    { return consoleModel; }
    String getConsoleName() const     { return consoleName; }
    String getConsoleFirmware() const { return consoleFirmware; }

    // Sufixo OSC de uma banda GEQ nativa (convenção X-Air, sem ponto em
    // 1k25/1k6/2k5/3k15/6k3/12k5) — espelha autoEqNativeGeqBandSuffix.
    static String outputEqGeqSuffix (int band)
    {
        static const char* const kS[31] = {
            "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160",
            "200", "250", "315", "400", "500", "630", "800", "1k", "1k25", "1k6",
            "2k", "2k5", "3k15", "4k", "5k", "6k3", "8k", "10k", "12k5", "16k",
            "20k"
        };
        return (band >= 0 && band < 31) ? String (kS[band]) : String ();
    }

    // Pede à mesa os valores atuais de todos os parâmetros de um canal.
    void requestChannel (int ch)
    {
        if (! active)
            return;

        pending.clear();
        pendingPos = 0;

        for (int id = 0; id < kNumParams; ++id)
            if (! (paramDef (id).headamp && ch >= 16))
                pending.push_back (paramAddress (ch, id));

        // Parâmetros fora da tabela (Inspector do mixer).
        pending.push_back (path (ch, "preamp/trim"));
        pending.push_back (path (ch, "dyn/hold"));
    }

private:
    static String path (int ch, const String& tail)
    {
        return "/ch/" + String (ch + 1).paddedLeft ('0', 2) + "/" + tail;
    }

    void send (const OSCMessage& m)
    {
        if (! active)
            return;

        sender.send (m);

        if (onLog)
        {
            String text = "OSC > " + m.getAddressPattern().toString();

            for (auto& arg : m)
            {
                if (arg.isFloat32())      text << " " << String (arg.getFloat32(), 3);
                else if (arg.isInt32())   text << " " << arg.getInt32();
                else if (arg.isString())  text << " " << arg.getString();
            }

            onLog (text);
        }
    }

    void sendQuery (const String& address)
    {
        if (! active)
            return;

        sender.send (OSCMessage (OSCAddressPattern (address)));
    }

    // True para as folhas de EQ NATIVO das saídas:
    //   /lr/{eq/on, eq/mode, geq/<banda>, insert/on}
    //   /bus/N/{eq/on, eq/mode, geq/<banda>, insert/on}
    // NÃO captura o PEQ de canal (/ch/NN/eq/...) nem /bus/N/{mix,config} —
    // esses seguem para os ramos existentes (sem engolir PEQ/mix).
    static bool isOutputEqAddress (const String& address)
    {
        auto p = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");

        if (p.isEmpty())
            return false;

        if (p[0] == "lr")
        {
            if (p.size() == 3 && p[1] == "eq" && (p[2] == "on" || p[2] == "mode"))
                return true;
            if (p.size() == 3 && p[1] == "geq")
                return true;
            if (p.size() == 3 && p[1] == "insert" && p[2] == "on")
                return true;
            return false;
        }

        if (p[0] == "bus" && p.size() == 4 && p[1].length() <= 6)
        {
            if (p[2] == "eq" && (p[3] == "on" || p[3] == "mode"))
                return true;
            if (p[2] == "geq")
                return true;
            if (p[2] == "insert" && p[3] == "on")
                return true;
        }

        return false;
    }

    // Remove um endereço da fila de reenvio (a mesa respondeu).
    void markOutputEqAnswered (const String& address)
    {
        outputEqPending.erase (
            std::remove_if (outputEqPending.begin(), outputEqPending.end(),
                            [&] (const OutputEqQuery& q) { return q.address == address; }),
            outputEqPending.end());
    }

    void setConnected (bool c)
    {
        if (connected == c && session.oscConnected == c)
            return;

        connected = c;
        session.oscConnected = c;
        session.sendChangeMessage();
    }

    void timerCallback() override
    {
        ++ticks;

        // Nos primeiros instantes, pergunta nome, cor, fader e mute de cada canal (um canal por vez)
        if (queryIndex < kNumChannels)
        {
            sendQuery (path (queryIndex, "config/name"));
            sendQuery (path (queryIndex, "config/color"));   // cor do canal na mesa (X Air 0..15)
            sendQuery (path (queryIndex, "mix/fader"));
            sendQuery (path (queryIndex, "mix/on"));
            sendQuery ("/-stat/solosw/" + String (queryIndex + 1).paddedLeft ('0', 2));
            sendQuery (path (queryIndex, "dyn/on"));

            if (queryIndex < 16)
                sendQuery ("/headamp/" + String (queryIndex + 1).paddedLeft ('0', 2) + "/gain");

            ++queryIndex;
        }

        // Fila de perguntas sobre os parâmetros do canal selecionado
        for (int k = 0; k < 6 && pendingPos < pending.size(); ++k)
            sendQuery (pending[pendingPos++]);

        if (pendingPos >= pending.size())
        {
            pending.clear();
            pendingPos = 0;
        }

        // Leituras pontuais de +48V (AutoEQ: sincronia ao trocar de canal).
        // Fila própria, drenada aos poucos para não inundar a mesa.
        for (int k = 0; k < 2 && phantomPendingPos < phantomPending.size(); ++k)
            sendQuery (phantomPending[phantomPendingPos++]);

        if (phantomPendingPos >= phantomPending.size())
        {
            phantomPending.clear();
            phantomPendingPos = 0;
        }

        // Readback do slot FX (AutoEQ): tipo + bandas + insert, poucos por
        // tick (fila dedicada, sem conflitar com as demais).
        for (int k = 0; k < 8 && fxPendingPos < fxPending.size(); ++k)
            sendQuery (fxPending[fxPendingPos++]);

        if (fxPendingPos >= fxPending.size())
        {
            fxPending.clear();
            fxPendingPos = 0;
        }

        // Readback do EQ NATIVO (AutoEQ): fila COM REENVIO (round-robin, até 6
        // por tick). Cada consulta não-respondida é reenviada até
        // kOutputEqMaxRetries vezes e depois abandonada — tolerância a perda
        // UDP (a sonda viu /bus/1/eq/on sumir numa janela de 1 s). Respostas
        // removem o endereço da fila via markOutputEqAnswered.
        if (! outputEqPending.empty())
        {
            const size_t n = outputEqPending.size();
            if (outputEqDrainIdx >= n)
                outputEqDrainIdx = 0;

            int sent = 0;
            for (size_t k = 0; k < n && sent < 6; ++k)
            {
                auto& q = outputEqPending[outputEqDrainIdx];
                outputEqDrainIdx = (outputEqDrainIdx + 1) % n;

                if (q.retries < kOutputEqMaxRetries)
                {
                    sendQuery (q.address);
                    ++q.retries;
                    ++sent;
                }
            }

            outputEqPending.erase (
                std::remove_if (outputEqPending.begin(), outputEqPending.end(),
                                [] (const OutputEqQuery& q) { return q.retries >= kOutputEqMaxRetries; }),
                outputEqPending.end());

            if (! outputEqPending.empty())
                outputEqDrainIdx %= outputEqPending.size();
        }

        // Readback do roteamento In/Out (painel In/Out): ~10 por tick para não
        // inundar a mesa; fila dedicada, independente da de parâmetros de canal.
        for (int k = 0; k < 10 && routingPendingPos < routingPending.size(); ++k)
            sendQuery (routingPending[routingPendingPos++]);

        if (routingPendingPos >= routingPending.size())
        {
            routingPending.clear();
            routingPendingPos = 0;
        }

        // Readback do Fader Flip (Mixer): nome + fader do alvo + 18 envios.
        for (int k = 0; k < 10 && flipPendingPos < flipPending.size(); ++k)
            sendQuery (flipPending[flipPendingPos++]);

        if (flipPendingPos >= flipPending.size())
        {
            flipPending.clear();
            flipPendingPos = 0;
        }

        // Varredura de solo/comp: 1 canal por ciclo (a cada 0,5 s; ciclo completo
        // cobre os 18 canais). Evita flood de queries na mesa.
        if (ticks % 10 == 0)
        {
            sendQuery ("/-stat/solosw/" + String (soloSweepIndex + 1).paddedLeft ('0', 2));
            sendQuery (path (soloSweepIndex, "dyn/on"));

            // Níveis dos envios para os 6 buses: mantém o mixer mostrando o que
            // está configurado na mesa (~9 s para varrer os 18 canais).
            for (int bus = 1; bus <= 6; ++bus)
            {
                const auto mix = String (bus).paddedLeft ('0', 2);
                sendQuery (path (soloSweepIndex, "mix/" + mix + "/level"));
                sendQuery (path (soloSweepIndex, "mix/" + mix + "/on"));
            }

            soloSweepIndex = (soloSweepIndex + 1) % kNumChannels;
        }

        // A mesa só avisa mudanças enquanto recebe /xremote (renovar a cada poucos segundos)
        if (ticks % 160 == 1)
            sendQuery ("/xremote");

        // Heartbeat ativo: mesa ociosa não pode ser confundida com mesa sumiu.
        // `/xinfo` responde sem depender de mudanças de canal. Quando
        // desconectado, tenta reacordar; quando conectado, renova a liveness.
        constexpr int heartbeatTicks = 30;       // ~1,5 s @ 50 ms
        if (ticks % heartbeatTicks == 0)
            sendQuery ("/xinfo");

        // Liveness: 6 s sem NENHUMA resposta = mesa sumiu; mais folga que
        // heartbeat periódico, evita piscar numa mesa conectada porém ociosa.
        constexpr int replyTimeoutTicks = 120;   // ~6 s @ 50 ms
        if (++ticksSinceReply >= replyTimeoutTicks && ! timedOut)
        {
            timedOut = true;

            if (connected)
                setConnected (false);

            session.sendChangeMessage();
        }

        // 0.3.1: avisa quando a mesa para de responder (uma vez por queda)
        if (timedOut && ! connectionLostFired)
        {
            connectionLostFired = true;

            if (onConnectionLost != nullptr)
                onConnectionLost();
        }
    }

    void oscMessageReceived (const OSCMessage& m) override
    {
        ticksSinceReply = 0;   // qualquer pacote prova que a mesa está viva
        const auto address = m.getAddressPattern().toString();

        if (address == "/xinfo" || address == "/info")
        {
            // /xinfo: 4 strings (ip, nome, modelo, firmware). O modelo decide
            // se o destino nativo de EQ de saída é permitido (X32/M32 bloqueia).
            if (m.size() >= 4 && m[0].isString())
            {
                consoleName     = m[1].getString();
                consoleModel    = m[2].getString();
                consoleFirmware = m[3].getString();
            }

            timedOut = false;
            connectionLostFired = false;
            setConnected (true);
            return;
        }

        // Readback do EQ NATIVO das saídas (AutoEQ): /lr/{eq,geq,insert} e
        // /bus/N/{eq,geq,insert}. INTERCEPTA antes do ramo genérico /bus/ (que
        // engoliria tails desconhecidos) e SEM tocar no PEQ de canal (/ch/NN/eq)
        // nem em /bus/N/{mix,config}. Só as folhas eq/on, eq/mode, geq/<banda>
        // e insert/on são capturadas.
        if (isOutputEqAddress (address))
        {
            if (m.size() >= 1)
            {
                float v = 0.0f;

                if (m[0].isInt32())        v = (float) m[0].getInt32();
                else if (m[0].isFloat32()) v = m[0].getFloat32();
                else return;

                if (v == v)   // NaN de pacote spoofado não entra
                {
                    outputEqValues[address] = v;
                    markOutputEqAnswered (address);   // tira da fila de reenvio
                    timedOut = false;
                    connectionLostFired = false;
                    setConnected (true);
                }
            }
            return;
        }

        // Readback do roteamento In/Out: /routing/... e /ch/NN/config/{insrc,rtnsrc}.
        // Guardado em routingValues (endereço -> valor). Aceita int ou float.
        {
            const bool isRouting = address.startsWith ("/routing/")
                || (address.startsWith ("/ch/")
                    && (address.endsWith ("/config/insrc") || address.endsWith ("/config/rtnsrc")));

            if (isRouting && m.size() >= 1)
            {
                int v = 0;

                if (m[0].isInt32())
                    v = m[0].getInt32();
                else if (m[0].isFloat32())
                    v = (int) std::lround (m[0].getFloat32());
                else
                    return;   // não é valor: ignora

                routingValues[address] = v;
                timedOut = false;
                connectionLostFired = false;
                setConnected (true);
                return;
            }
        }

        // Master LR: fader/on reais.
        if (address == "/lr/mix/fader" && m.size() >= 1 && m[0].isFloat32())
        {
            mainFader = juce::jlimit (0.0f, 1.0f, m[0].getFloat32());
            timedOut = false;
            connectionLostFired = false;
            setConnected (true);
            session.sendChangeMessage();
            return;
        }

        if (address == "/lr/mix/on" && m.size() >= 1 && m[0].isInt32())
        {
            mainMuted = (m[0].getInt32() == 0);
            session.sendChangeMessage();
            return;
        }

        // Solo por canal: /ch/NN/solo  (valor 0=off, 1=on)
        if (address.startsWith ("/ch/") && address.endsWith ("/solo") && m.size() >= 1 && m[0].isInt32())
        {
            auto chParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "ch","01","solo"
            if (chParts.size() >= 2 && chParts[0] == "ch")
            {
                int ch = chParts[1].getIntValue() - 1;   // 1-based -> 0-based
                if (ch >= 0 && ch < kNumChannels)
                {
                    bool on = m[0].getInt32() != 0;
                    session[ch].solo = on;
                    session.sendChangeMessage();
                }
            }
            return;
        }

        // Solo por canal empurrado pela mesa: /-stat/solosw/NN (valor 0/1).
        if (address.startsWith ("/-stat/solosw/") && m.size() >= 1 && m[0].isInt32())
        {
            auto stParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "-stat","solosw","01"
            if (stParts.size() >= 3 && stParts[0] == "-stat" && stParts[1] == "solosw" && stParts[2].length() <= 6)
            {
                const int ch = stParts[2].getIntValue() - 1;
                if (ch >= 0 && ch < kNumChannels)
                {
                    session[ch].solo = m[0].getInt32() != 0;
                    session.sendChangeMessage();
                }
            }
            return;
        }

        // Fader individual do canal: /ch/NN/mix/fader
        if (address.startsWith ("/ch/") && address.endsWith ("/mix/fader") && m.size() >= 1 && m[0].isFloat32())
        {
            auto chParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "ch","01","mix","fader"
            if (chParts.size() >= 2 && chParts[0] == "ch")
            {
                int ch = chParts[1].getIntValue() - 1;   // 1-based -> 0-based
                if (ch >= 0 && ch < kNumChannels)
                {
                    session[ch].fader = juce::jlimit (0.0f, 1.0f, m[0].getFloat32());
                    session.sendChangeMessage();
                }
            }
            return;
        }

        // Mute individual do canal: /ch/NN/mix/on
        if (address.startsWith ("/ch/") && address.endsWith ("/mix/on") && m.size() >= 1 && m[0].isInt32())
        {
            auto chParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "ch","01","mix","on"
            if (chParts.size() >= 2 && chParts[0] == "ch")
            {
                int ch = chParts[1].getIntValue() - 1;   // 1-based -> 0-based
                if (ch >= 0 && ch < kNumChannels)
                {
                    session[ch].muted = (m[0].getInt32() == 0);   // "on"=1 means unmuted in X Air
                    session.sendChangeMessage();
                }
            }
            return;
        }

        if (m.size() < 1)
            return;

        // Parâmetros do canal (ganho, gate, compressor, EQ...)
        int pch = -1;
        const int pid = paramFromAddress (address, pch);

        if (pid >= 0)
        {
            const auto& d = paramDef (pid);
            double value = 0.0;

            if (d.conv == Conv::Int)
            {
                if (m[0].isInt32())        value = m[0].getInt32();
                else if (m[0].isFloat32()) value = m[0].getFloat32();
                else return;

                value = juce::jlimit (d.lo, d.hi, value);   // Int fora da faixa não entra
            }
            else
            {
                if (! m[0].isFloat32()) return;
                value = fromOsc01 (d, m[0].getFloat32());
            }

            if (! (value == value))   // NaN de pacote spoofado não vira parâmetro
                return;

            session[pch].p[(size_t) pid] = value;

            // Readback confirmado pela mesa (push xremote ou resposta a query):
            // alimenta a sincronia do checkbox +48V do AutoEQ sem inventar SET.
            if (pid == pPhantom)
                phantomReadback[pch] = (value > 0.5);

            timedOut = false;
            connectionLostFired = false;
            setConnected (true);
            session.sendChangeMessage();
            return;
        }

        // Readback do slot FX (AutoEQ direto): /fx/N/type, /fx/N/par/NN e
        // /lr|/bus/insert/{sel,on}. Valores guardados em fxValues — usados no
        // snapshot de Restore e na confirmação do tipo após Aplicar.
        if (address.startsWith ("/fx/")
            || address.startsWith ("/lr/insert/")
            || (address.startsWith ("/bus/") && address.contains ("/insert/")))
        {
            if (m.size() < 1)
                return;

            float v = 0.0f;

            if (m[0].isInt32())        v = (float) m[0].getInt32();
            else if (m[0].isFloat32()) v = m[0].getFloat32();
            else return;

            if (v == v)   // NaN de pacote spoofado não entra
            {
                fxValues[address] = v;
                timedOut = false;
                connectionLostFired = false;
                setConnected (true);
            }
            return;
        }

        // FX send real: /fxsend/N/config/name + /fxsend/N/mix/fader + /fxsend/N/mix/on
        // (N = 1..4; targets 7..10).
        if (address.startsWith ("/fxsend/"))
        {
            auto fxParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "fxsend","1","mix","fader"

            if (fxParts.size() < 4 || fxParts[0] != "fxsend")
                return;
            if (fxParts[1].length() > 6)
                return;

            const int slot = juce::jlimit (1, 4, fxParts[1].getIntValue());
            const int target = 6 + slot - 1;   // FX1 target 7 ... FX4 target 10
            bool fxChanged = false;

            if (fxParts[2] == "config" && fxParts[3] == "name" && m[0].isString())
            {
                busNames[(size_t) target] = m[0].getString();
                fxChanged = true;
            }
            else if (fxParts[2] == "mix" && fxParts[3] == "fader" && m[0].isFloat32())
            {
                const float fv = m[0].getFloat32();
                if (fv == fv)
                {
                    busVolumes[(size_t) target] = juce::jlimit (0.0f, 1.0f, fv);
                    fxChanged = true;
                }
            }
            else if (fxParts[2] == "mix" && fxParts[3] == "on" && m[0].isInt32())
            {
                busMuted[(size_t) target] = (m[0].getInt32() == 0);   // "on"=1 = sem mute
                fxChanged = true;
            }

            if (fxChanged)
            {
                timedOut = false;
                connectionLostFired = false;
                setConnected (true);
                session.sendChangeMessage();
            }
            return;
        }

        // Bus real: /bus/N/config/name + /bus/N/mix/fader
        if (address.startsWith ("/bus/"))
        {
            auto busParts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "bus","1","mix","fader"

            if (busParts.size() < 4 || busParts[0] != "bus")
                return;
            if (busParts[1].length() > 6)
                return;   // token absurdo: atoi estouraria signed (UB)

            const int bus = juce::jlimit (1, 6, busParts[1].getIntValue()) - 1;
            bool busChanged = false;

            if (busParts[2] == "config" && busParts[3] == "name" && m[0].isString())
            {
                busNames[(size_t) bus] = m[0].getString();
                busChanged = true;
            }
            else if (busParts[2] == "mix" && busParts[3] == "fader" && m[0].isFloat32())
            {
                const float fv = m[0].getFloat32();
                if (fv == fv)
                {
                    busVolumes[(size_t) bus] = juce::jlimit (0.0f, 1.0f, fv);
                    busChanged = true;
                }
            }
            else if (busParts[2] == "mix" && busParts[3] == "on" && m[0].isInt32())
            {
                busMuted[(size_t) bus] = (m[0].getInt32() == 0);   // "on"=1 = sem mute
                busChanged = true;
            }

            if (busChanged)
            {
                timedOut = false;
                connectionLostFired = false;
                setConnected (true);
                session.sendChangeMessage();
            }
            return;
        }

        // Nome, fader e mute do canal + per-channel send levels
        if (! address.startsWith ("/ch/"))
            return;

        auto parts = StringArray::fromTokens (address.trimCharactersAtStart ("/"), "/", "");   // "ch","01","mix","fader"

        if (parts.size() < 4)
            return;

        if (parts[1].length() > 6)
            return;   // token absurdo: atoi estouraria signed (UB)

        const int ch = parts[1].getIntValue() - 1;

        if (ch < 0 || ch >= kNumChannels)
            return;

        const auto kind = parts[2] + "/" + parts[3];
        bool changed = false;

        // Send level canal -> Bus/AUX: /ch/NN/mix/MM/level (MM=1..6; normalized 0..1)
        if (parts.size() >= 5 && parts[2] == "mix" && parts[4] == "level"
            && parts[3].length() <= 6 && m[0].isFloat32())
        {
            const int bus = juce::jlimit (1, kMonitorTargets, parts[3].getIntValue()) - 1;
            const float sendLevel = m[0].getFloat32();

            if (sendLevel == sendLevel)
            {
                channelSendLevels[(size_t) bus][(size_t) ch] = juce::jlimit (0.0f, 1.0f, sendLevel);
                changed = true;
            }
        }
        else if (parts.size() >= 5 && parts[2] == "mix" && parts[4] == "on"
                 && parts[3].length() <= 6 && m[0].isInt32())
        {
            const int bus = juce::jlimit (1, kMonitorTargets, parts[3].getIntValue()) - 1;
            channelSendOn[(size_t) bus][(size_t) ch] = (m[0].getInt32() != 0);
            changed = true;
        }
        else if (kind == "preamp/trim" && m[0].isFloat32())
        {
            session[ch].trimDb = juce::jlimit (-18.0f, 18.0f, m[0].getFloat32());
            changed = true;
        }
        else if (kind == "dyn/hold" && m[0].isFloat32())
        {
            session[ch].dynHoldMs = juce::jlimit (0.0f, 2000.0f, m[0].getFloat32());
            changed = true;
        }
        else if (kind == "mix/fader" && m[0].isFloat32())
        {
            const float fv = m[0].getFloat32();

            if (fv == fv)   // ignora NaN; satura na faixa do fader
            {
                session[ch].fader = juce::jlimit (0.0f, 1.0f, fv);
                changed = true;
            }
        }
        else if (kind == "mix/pan" && m[0].isFloat32())
        {
            const float pv = m[0].getFloat32();

            if (pv == pv)
            {
                session[ch].pan = juce::jlimit (0.0f, 1.0f, pv);
                changed = true;
            }
        }
        else if (kind == "mix/on" && m[0].isInt32())
        {
            session[ch].muted = (m[0].getInt32() == 0);
            changed = true;
        }
        else if (kind == "config/name" && m[0].isString())
        {
            auto n = m[0].getString();
            session[ch].name = n.isEmpty() ? "Canal " + String (ch + 1) : n;
            changed = true;
        }
        else if (kind == "config/color" && m[0].isInt32())
        {
            session[ch].color = juce::jlimit (0, 15, m[0].getInt32());   // X Air 0..15
            changed = true;
        }

        if (changed)
        {
            timedOut = false;
            connectionLostFired = false;
            setConnected (true);
            session.sendChangeMessage();
        }
    }

    Session& session;
    std::unique_ptr<DatagramSocket> socket;
    OSCSender sender;
    OSCReceiver receiver;
    bool active = false, connected = false, timedOut = false, connectionLostFired = false;
    int ticks = 0, queryIndex = 0, soloSweepIndex = 0;
    int ticksSinceReply = 0;   // ticks (50 ms) desde a última resposta da mesa
    std::vector<String> pending;
    size_t pendingPos = 0;

    // Readback do roteamento In/Out (requestRoutingState -> routingValues).
    std::vector<String> routingPending;
    size_t routingPendingPos = 0;
    std::unordered_map<String, int> routingValues;

    // Sincronia do +48V: leituras pendentes (requestPhantomState) e confirmações
    // recebidas da mesa (push xremote /headamp/NN/phantom).
    std::vector<String> phantomPending;
    size_t phantomPendingPos = 0;
    std::unordered_map<int, bool> phantomReadback;

    // Slot FX (AutoEQ): leituras pendentes (requestFxState) e readback em
    // cache (endereço -> valor) de /fx/N/type, /fx/N/par/NN e inserts.
    std::vector<String> fxPending;
    size_t fxPendingPos = 0;
    std::unordered_map<String, float> fxValues;

    // EQ NATIVO das saídas (AutoEQ): modelo/console (do /xinfo) + fila de
    // readback COM REENVIO (tolerância a perda UDP) + cache de valores.
    String consoleModel, consoleName, consoleFirmware;

    struct OutputEqQuery { String address; int retries = 0; };
    std::vector<OutputEqQuery> outputEqPending;
    size_t outputEqDrainIdx = 0;
    std::unordered_map<String, float> outputEqValues;
    static constexpr int kOutputEqMaxRetries = 4;

    // Fila de readback do Fader Flip (requestFaderFlipReadback), drenada no
    // timerCallback (~10 por tick), independente das filas de canal e In/Out.
    std::vector<String> flipPending;
    size_t flipPendingPos = 0;

    std::array<std::array<float, kNumChannels>, kMonitorTargets> channelSendLevels {};
    std::array<std::array<bool, kNumChannels>, kMonitorTargets> channelSendOn {};
    std::array<float, kMonitorTargets> busVolumes {};
    std::array<String, kMonitorTargets> busNames {};
    std::array<bool, kMonitorTargets> busMuted {};
    float mainFader = 0.75f;   // LR (0..1, escala X Air)
    bool mainMuted = false;

public:
    float getMainFader() const { return mainFader; }
    void setMainFader (float v) { mainFader = juce::jlimit (0.0f, 1.0f, v); }
    bool isMainMuted() const  { return mainMuted; }
};
