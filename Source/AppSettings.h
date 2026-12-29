#pragma once

#include "Session.h"
#include "PluginScenes.h"

inline File appDataDir()
{
    auto d = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("MR18Daw");
    d.createDirectory();
    return d;
}

// Padrões do usuário, salvos em ~/Library/Application Support/MR18Daw/settings.xml
struct AppSettings
{
    String language = "pt";        // "pt" = português do Brasil, "en" = English
    File recordingsFolder;         // onde as gravações são salvas
    String mixerIp;                // IP da MR18
    bool autoConnect = false;      // conectar à mesa ao abrir
    bool autoDiscover = true;      // procurar a mesa na rede automaticamente (0.3.1)
    bool usbFailsafe = true;       // se a USB cair, voltar para a entrada física (0.3.1)
    bool alwaysOnTop = false;      // manter a janela principal sempre por cima
    bool useVst3 = true;
    bool useAu = true;

    // Metrônomo
    int metronomeOutputChannel = -1;   // saída padrão do metrônomo; -1 = kOutputMaster (1+2), -2 = kOutputOff
    double metronomeVolumeDb = -6.0;   // volume do clique (knob no envelope de tempo)
    String metronomeSoundPath;         // WAV customizado p/ som do metrônomo; vazio = som padrão
    bool metronomeOn = true;           // metrônomo ligado/desligado (restaura ao reabrir)
    String lastProjectPath;            // último projeto aberto (.mr18); reabre ao iniciar
    bool autoCheckUpdates = true;      // procurar atualização ao abrir o app
    String skippedVersion;             // versão dispensada ("Depois"); não avisa de novo até sair outra
    int trackHeaderWidth = 300;        // largura do cabeçalho das faixas (300 = padrão; divisa arrastável)
    int windowX = -1, windowY = -1;    // último layout da janela principal (-1 = centralizar)
    int windowWidth = 1440, windowHeight = 900;
    int lastMainTab = 0;              // 0 = Gravação, 1 = Mixer
    double arrangeZoomPps = 0.0;       // zoom horizontal da timeline (0 = padrão)
    bool remoteShowFirewallConfigured = false; // macOS Application Firewall: autorização única p/ Modo Show remoto
    String shortcuts;                  // atalhos personalizados: "id=descrição;id=descrição"
    String sceneMidi[kNumPluginScenes]; // vínculo MIDI dos botões de cena: "cc:canal:cc" / "note:canal:nota"

    // Modo Latência / IEM: calibração do teste de loopback, por dispositivo.
    // offset = medido (ida e volta) - estimado pelo driver; aplicado ao caminho ao vivo.
    String loopbackDeviceName;
    double loopbackOffsetMs = 0.0;
    double loopbackMeasuredMs = 0.0;
    int loopbackOutCh = -1;             // IO de Saída/canal da cadeia escolhido (id do combo)
    int loopbackInCh = -1;              // última entrada escolhida (id do combo)
    int loopbackDestination = 0;        // referência física XLR (0=Main LR, 1-6 Bus, 7-12 Aux, 13 Ch Direct)

    // Presets de roteamento In/Out (estilo X AIR Edit): XML <presetBook> com
    // nome -> estado. Escrito/salvo apenas na thread de mensagens (nunca na
    // thread de áudio).
    String inOutPresets;

    // Estado VIVO da matriz In/Out (todas as abas + Default Signal Tap), XML.
    // Persistido a cada alteração no XAirRoutingPanel (message thread) para o
    // LoopbackDialog mostrar o resumo da rota ativa sem abrir o painel.
    String inOutRoutingState;

    // Snapshot do GEQ NATIVO da saída pendente de restauração (AutoEQ).
    // Gravado ANTES de zerar o GEQ para medir; se o app cair, a próxima
    // abertura oferece restaurar. Limpo após restaurar ou confirmar a correção.
    // Formato: autoEqNativeSnapshotToString() ("bus|eqOn|eqMode|readCount|g0..g30|hasInsert|insertOn").
    String autoEqNativeSnapshot;

    static File file() { return appDataDir().getChildFile ("settings.xml"); }

    static File metronomeDir()
    {
        auto d = appDataDir().getChildFile ("metronome");
        d.createDirectory();
        return d;
    }

    void load()
    {
        if (auto xml = parseXML (file()))
        {
            language = xml->getStringAttribute ("language", "pt");
            recordingsFolder = File (xml->getStringAttribute ("recordingsFolder"));
            mixerIp = xml->getStringAttribute ("mixerIp");
            autoConnect = xml->getBoolAttribute ("autoConnect", false);
            autoDiscover = xml->getBoolAttribute ("autoDiscover", true);
            usbFailsafe = xml->getBoolAttribute ("usbFailsafe", true);
            alwaysOnTop = xml->getBoolAttribute ("alwaysOnTop", false);
            useVst3 = xml->getBoolAttribute ("useVst3", true);
            useAu = xml->getBoolAttribute ("useAu", true);
            metronomeOutputChannel = xml->getIntAttribute ("metronomeOutputChannel", -1);
            metronomeVolumeDb = xml->getDoubleAttribute ("metronomeVolumeDb", -6.0);
            metronomeSoundPath = xml->getStringAttribute ("metronomeSoundPath");
            metronomeOn = xml->getBoolAttribute ("metronomeOn", true);
            lastProjectPath = xml->getStringAttribute ("lastProjectPath");
            autoCheckUpdates = xml->getBoolAttribute ("autoCheckUpdates", true);
            skippedVersion = xml->getStringAttribute ("skippedVersion");
            trackHeaderWidth = xml->getIntAttribute ("trackHeaderWidth", 300);
            windowX = xml->getIntAttribute ("windowX", -1);
            windowY = xml->getIntAttribute ("windowY", -1);
            windowWidth = xml->getIntAttribute ("windowWidth", 1440);
            windowHeight = xml->getIntAttribute ("windowHeight", 900);
            lastMainTab = xml->getIntAttribute ("lastMainTab", 0);
            arrangeZoomPps = xml->getDoubleAttribute ("arrangeZoomPps", 0.0);
            remoteShowFirewallConfigured = xml->getBoolAttribute ("remoteShowFirewallConfigured", false);
            shortcuts = xml->getStringAttribute ("shortcuts");

            for (int i = 0; i < kNumPluginScenes; ++i)
                sceneMidi[i] = xml->getStringAttribute ("sceneMidi" + String (i));

            loopbackDeviceName = xml->getStringAttribute ("loopbackDeviceName");
            loopbackOffsetMs = xml->getDoubleAttribute ("loopbackOffsetMs", 0.0);
            loopbackMeasuredMs = xml->getDoubleAttribute ("loopbackMeasuredMs", 0.0);
            loopbackOutCh = xml->getIntAttribute ("loopbackOutCh", -1);
            loopbackInCh = xml->getIntAttribute ("loopbackInCh", -1);
            loopbackDestination = xml->getIntAttribute ("loopbackDestination", 0);
            inOutPresets = xml->getStringAttribute ("inOutPresets");
            inOutRoutingState = xml->getStringAttribute ("inOutRoutingState");
            autoEqNativeSnapshot = xml->getStringAttribute ("autoEqNativeSnapshot");
        }

        if (recordingsFolder == File())
            recordingsFolder = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("MR18Daw");
    }

    void save() const
    {
        XmlElement x ("settings");
        x.setAttribute ("language", language);
        x.setAttribute ("recordingsFolder", recordingsFolder.getFullPathName());
        x.setAttribute ("mixerIp", mixerIp);
        x.setAttribute ("autoConnect", autoConnect ? 1 : 0);
        x.setAttribute ("autoDiscover", autoDiscover ? 1 : 0);
        x.setAttribute ("usbFailsafe", usbFailsafe ? 1 : 0);
        x.setAttribute ("alwaysOnTop", alwaysOnTop ? 1 : 0);
        x.setAttribute ("useVst3", useVst3 ? 1 : 0);
        x.setAttribute ("useAu", useAu ? 1 : 0);
        x.setAttribute ("metronomeOutputChannel", metronomeOutputChannel);
        x.setAttribute ("metronomeVolumeDb", metronomeVolumeDb);
        x.setAttribute ("metronomeSoundPath", metronomeSoundPath);
        x.setAttribute ("metronomeOn", metronomeOn ? 1 : 0);
        x.setAttribute ("lastProjectPath", lastProjectPath);
        x.setAttribute ("autoCheckUpdates", autoCheckUpdates ? 1 : 0);
        x.setAttribute ("skippedVersion", skippedVersion);
        x.setAttribute ("trackHeaderWidth", trackHeaderWidth);
        x.setAttribute ("windowX", windowX);
        x.setAttribute ("windowY", windowY);
        x.setAttribute ("windowWidth", windowWidth);
        x.setAttribute ("windowHeight", windowHeight);
        x.setAttribute ("lastMainTab", lastMainTab);
        x.setAttribute ("arrangeZoomPps", arrangeZoomPps);
        x.setAttribute ("remoteShowFirewallConfigured", remoteShowFirewallConfigured ? 1 : 0);
        x.setAttribute ("shortcuts", shortcuts);

        for (int i = 0; i < kNumPluginScenes; ++i)
            x.setAttribute ("sceneMidi" + String (i), sceneMidi[i]);

        x.setAttribute ("loopbackDeviceName", loopbackDeviceName);
        x.setAttribute ("loopbackOffsetMs", loopbackOffsetMs);
        x.setAttribute ("loopbackMeasuredMs", loopbackMeasuredMs);
        x.setAttribute ("loopbackOutCh", loopbackOutCh);
        x.setAttribute ("loopbackInCh", loopbackInCh);
        x.setAttribute ("loopbackDestination", loopbackDestination);
        x.setAttribute ("inOutPresets", inOutPresets);
        x.setAttribute ("inOutRoutingState", inOutRoutingState);
        x.setAttribute ("autoEqNativeSnapshot", autoEqNativeSnapshot);

        // Escrita atômica (temp + rename na mesma pasta): crash no meio não
        // corrompe o settings.xml inteiro (antes: truncate in-place a cada tecla).
        const File dest = file();
        const File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");

        if (x.writeTo (tmp))
            tmp.moveFileTo (dest);
    }
};
