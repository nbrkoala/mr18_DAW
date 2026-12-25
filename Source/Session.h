#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <vector>
#include "Project.h"
#include "XAirParams.h"

using namespace juce;

// Tudo o que as telas compartilham sobre um canal.
struct ChannelState
{
    String name;
    bool muted = false;
    bool solo = false;
    float fader = 0.75f;              // 0..1, escala da X Air (0.75 = 0 dB)
    float pan = 0.5f;                // 0..1 (0.5 = centro), só usado pela aba Mixer
    bool armed = true;                // armado para gravar
    bool usb = false;                 // fonte do canal na mesa: false = entrada física, true = retorno USB
    Array<PluginDescription> chain;   // plugins escolhidos para este canal
    File takeFile;                    // WAV da última gravação deste canal (vazio = sem áudio)
    std::array<double, kNumParams> p; // ganho, fase, phantom, gate, compressor, EQ (valores reais)
    int color = -1;                   // cor do canal na mesa (X Air 0..15; -1 = desconhecido)
    float trimDb = 0.0f;              // /ch/NN/preamp/trim (fora da tabela de parâmetros)
    float dynHoldMs = 0.0f;           // /ch/NN/dyn/hold (fora da tabela de parâmetros)

    ChannelState()
    {
        for (int i = 0; i < kNumParams; ++i)
            p[(size_t) i] = paramDef (i).def;
    }
};

// Quando algo muda, a Session avisa todas as telas (sendChangeMessage).
class Session : public ChangeBroadcaster
{
public:
    // Faixa de gravação dinâmica do projeto (pode ser adicionada/removida)
    struct TrackDef
    {
        static constexpr int kInputOff    = -1;   // entrada OFF (não grava)
        static constexpr int kOutputMaster = -1;  // L/R master
        static constexpr int kOutputOff   = -2;   // saída OFF (não toca em lugar nenhum)

        String name = "Faixa";
        int inputChannel = 0;   // 0..17 = entrada da mesa; -1 = OFF
        int outputChannel = 0;  // 0..17 = USB; -1 = L/R master; -2 = OFF
        bool armed = false;
        bool muted = false;
        bool solo = false;
        bool isMetronome = false;   // track de metrônomo (áudio sintetizado / clique); sempre primeira
        bool inputMetronome = false; // entrada virtual METRÔNOMO: clipes de clique gerados, sem canal físico
        bool isMidi = false;        // faixa somente comandos MIDI
        bool isFolder = false;      // pasta: sem canal/clipes, só organiza faixas
        int folderId = -1;          // >0: id da pasta-mãe (na própria pasta, o seu próprio id)
        bool folderCollapsed = false; // só na pasta: filhos escondidos (visual)
        double volumeDb = 0.0;      // volume da track (dB); 0 = neutro. independente por track

        // MIDI external routing per track. `midiOutputId` = MidiDeviceInfo::identifier.
        int midiOutput = -1;        // legado; output real = midiOutputId
        String midiOutputId;        // vazio = no output
        int midiChannel = 1;        // 1..16
        String midiInputId;         // vazio + midiInputAllSources=true = all
        int midiInputChannel = 0;   // 0=all, 1..16
        bool midiThru = false;
        bool midiInputAllSources = true;

        // Mensagens MIDI de envio rápido (clique direito na trilha MIDI → editar/enviar).
        // Cada mensagem tem type, channel, data1, data2, etc. (como Project::MidiEvent).
        std::vector<Project::MidiEvent> midiSendMessages;

        // Cenas de plugins agendadas na timeline (pista MIDI): disparam quando o playhead passa.
        std::vector<PluginSceneTrigger> sceneTriggers;

        File takeFile;          // WAV da última gravação desta faixa

        // Nome do arquivo gravado (vazio se a entrada estiver OFF).
        // Saneado como componente único: '/' ou '\' no nome viraria caminho
        // (ex.: nome "../take" escaparia da pasta do take via getChildFile).
        String takeFileName (int index) const
        {
            if (inputMetronome || inputChannel < 0)
                return {};

            String base = name.isEmpty() ? ("Faixa " + String (index + 1)) : name;

            {
                String cleaned;
                for (int i = 0; i < base.length(); ++i)
                {
                    if (base[i] == '/' || base[i] == '\\' || base[i] < 32)
                        cleaned += '_';
                    else
                        cleaned += base[i];
                }
                base = cleaned;
            }

            if (base == "." || base == "..")
                base = "_" + base;

            return base + "_" + String (inputChannel + 1).paddedLeft ('0', 2) + ".wav";
        }
    };

    Session()
    {
        for (int i = 0; i < kNumChannels; ++i)
            channels[(size_t) i].name = "Canal " + String (i + 1);
    }

    ChannelState& operator[] (int i) { return channels[(size_t) jlimit (0, kNumChannels - 1, i)]; }

    int selected = 0;                  // canal selecionado
    bool mixerUsbRecognized = false;   // MR18 detectada via USB
    bool oscConnected = false;         // MR18 respondendo pela rede
    bool recording = false;
    bool playing = false;
    File lastTakeFolder;

    // Faixas dinâmicas do projeto (adicionadas pelo usuário)
    std::vector<TrackDef> trackDefs;

    void addTrackDef (const String& name, int inCh, int outCh)
    {
        TrackDef t;
        t.name = name.isEmpty() ? ("Faixa " + String (trackDefs.size() + 1)) : name;
        t.inputChannel = (inCh < 0) ? TrackDef::kInputOff : jlimit (0, kNumChannels - 1, inCh);
        t.outputChannel = outCh;
        trackDefs.push_back (t);
        sendChangeMessage();
    }

    void removeTrackDef (int index)
    {
        if (isPositiveAndBelow (index, (int) trackDefs.size()))
        {
            trackDefs.erase (trackDefs.begin() + index);
            sendChangeMessage();
        }
    }

private:
    std::array<ChannelState, kNumChannels> channels;
};
