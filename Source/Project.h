#pragma once

#include "Utf8Trans.h"
#include "PluginScenes.h"
#include <juce_core/juce_core.h>
#include <vector>
#include <cmath>
#include <cstring>

using namespace juce;

// Modelo de projeto da guia Gravação: faixas, clipes, takes, marcadores,
// regiões, mapa de tempo, setlist, click e eventos MIDI.
// Persistência em XML (`.mr18`).
namespace Project
{
    // Mesmos valores usados em Session::TrackDef.
    static constexpr int kInputOff     = -1;
    static constexpr int kOutputMaster = -1;
    static constexpr int kOutputOff    = -2;

    struct TempoPoint
    {
        double timeSec = 0.0;
        double bpm = 120.0;
        int numerator = 4, denominator = 4;
    };

    struct MidiEvent
    {
        int track = 0;
        double timeSec = 0.0;
        int type = 0;        // 0=noteOn 1=noteOff 2=CC 3=program 4=pitchBend 5=pressure 6=polyPressure 7=SysEx
        int channel = 1;
        int channelMask = 0;       // bit0=canal 1..bit15=canal 16; 0 = só `channel`
        int data1 = 0, data2 = 0;   // pitchBend: data1=0..16383; others clamped 0..127 by renderer
        double lengthSec = 0.0;   // duração da nota (para note on / note + duração)
        std::vector<uint8> sysEx;   // SysEx inner bytes; renderer adds F0/F7. Stored as hex in .mr18.
    };

    struct Track
    {
        String name = "Faixa";
        uint32 colour = 0xff4aa3d8;
        bool armed = false;
        bool muted = false;
        bool solo = false;
        double volumeDb = 0.0;      // 0 dB = neutro
        double pan = 0.0;           // -1 esquerda .. +1 direita
        int inputChannel = 0;       // 0..17 = entrada da mesa; -1 = OFF
        int outputChannel = 0;      // 0..17 = USB; -1 = L/R master; -2 = OFF
        double height = 80.0;
        int folderDepth = 0;        // recuo visual de pasta do Reaper
        bool isMidi = false;        // faixa de controle MIDI
        bool isMetronome = false;   // track de metrônomo (clique); sempre primeira, mutável/solo
        bool inputMetronome = false; // entrada virtual METRÔNOMO (clipes de clique gerados)
        bool isFolder = false;      // pasta: sem canal/clipes, só organiza faixas
        int folderId = -1;          // >0: id da pasta-mãe (na própria pasta, o seu próprio id)
        bool folderCollapsed = false; // só na pasta: filhos escondidos (visual)
        int midiOutput = -1;        // índice da porta MIDI de saída (legado .rpp; roteamento real usa midiOutputId)
        String midiOutputId;        // MidiDeviceInfo::identifier; vazio = no output
        int midiChannel = 1;        // canal MIDI 1..16
        String midiInputId;         // fonte MIDI selecionada; vazio = all/none conforme `midiInputAllSources`
        int midiInputChannel = 0;   // 0=all, 1..16 canal específico
        bool midiThru = false;      // encaminha entrada desta faixa para `midiOutputId/midiChannel`
        bool midiInputAllSources = true;   // aceita qualquer entrada quando `midiInputId` vazio
        std::vector<MidiEvent> midiSendMessages;   // mensagens de envio rápido (clique direito na timeline)
        std::vector<PluginSceneTrigger> sceneTriggers;   // cenas de plugins agendadas na timeline (pista MIDI)
        String note;
    };

    struct Clip
    {
        int track = 0;
        double positionSec = 0.0;   // início na timeline
        double lengthSec = 0.0;     // duração na timeline
        double offsetSec = 0.0;     // início dentro do arquivo (SOFFS)
        double playRate = 1.0;      // 1.0 = velocidade normal
        double fadeInSec = 0.0;
        double fadeOutSec = 0.0;
        double gain = 1.0;
        double pan = 0.0;
        bool muted = false;
        bool loop = false;
        bool isClick = false;       // item de click (gerado, sem arquivo)
        bool isMidi = false;
        bool missing = false;       // mídia não encontrada
        String file;                // caminho resolvido
        String sourceFile;          // caminho original do projeto
        String name;
    };

    struct Marker
    {
        int id = 0;
        double timeSec = 0.0;
        String name;
        bool isRegion = false;
        double endSec = -1.0;
    };

    struct Region
    {
        int id = 0;
        double startSec = 0.0, endSec = 0.0;
        String name;
        double bpm = 120.0;
        int colour = 0x4455a3d4;   // preenchimento ARGB (por região ou todas iguais)
        int pauseAfterSec = 0;      // pausa depois desta região, só quando `regionEndAction=Avançar`; 0..999
    };

    // Procura por nome de arquivo, sem diferenciar maiúsculas/minúsculas.
    inline File findMediaRecursive (const File& dir, const String& fileName, int depth)
    {
        if (depth < 0 || ! dir.isDirectory() || fileName.isEmpty())
            return {};

        Array<File> files;
        dir.findChildFiles (files, File::findFiles, false);

        for (auto& f : files)
            if (f.getFileName().equalsIgnoreCase (fileName))
                return f;

        if (depth == 0)
            return {};

        Array<File> dirs;
        dir.findChildFiles (dirs, File::findDirectories, false);

        for (auto& d : dirs)
        {
            auto found = findMediaRecursive (d, fileName, depth - 1);

            if (found.existsAsFile())
                return found;
        }

        return {};
    }

    struct Data
    {
        String name = "Projeto";
        String artist;            // metadados do projeto (Informações do projeto)
        String genre;
        String comment;
        double bpm = 120.0;
        int numerator = 4, denominator = 4;
        double sampleRate = 48000.0;
        int bitDepth = 24;
        String projectDir;

        std::vector<TempoPoint> tempoMap;
        std::vector<Track> tracks;
        std::vector<Clip> clips;
        std::vector<Marker> markers;
        std::vector<Region> regions;
        std::vector<int> setlist;          // ids das regiões na ordem da playlist SWS
        int regionEndAction = 0;           // 0=Parar, 1=Loopar, 2=Avançar p/ próxima, 3=Tocar faixa e parar
        bool showMode = false;             // Modo Show completo liberado só para Buses marcados
        String showModeAllowedBusIds;      // ids separados por vírgula (1..6 Bus; 7..8 FXSnd); vazio = nenhum
        std::vector<MidiEvent> midiEvents;

        String clickUp, clickDown;         // samples do metrônomo

        bool isEmpty() const { return tracks.empty() && clips.empty(); }

        double lengthSeconds() const
        {
            double t = 0.0;

            for (auto& c : clips)
                t = jmax (t, c.positionSec + c.lengthSec);

            for (auto& r : regions)
                t = jmax (t, r.endSec);

            return t;
        }

        double bpmAt (double sec) const
        {
            if (tempoMap.empty())
                return jmax (1.0, bpm);

            double v = tempoMap.front().bpm;

            for (auto& p : tempoMap)
            {
                if (p.timeSec > sec)
                    break;

                v = p.bpm;
            }

            return jmax (1.0, v);
        }

        int numeratorAt (double sec) const
        {
            if (tempoMap.empty())
                return jmax (1, numerator);

            int v = tempoMap.front().numerator;

            for (auto& p : tempoMap)
            {
                if (p.timeSec > sec)
                    break;

                v = p.numerator;
            }

            return jmax (1, v);
        }

        int denominatorAt (double sec) const
        {
            if (tempoMap.empty())
                return jmax (1, denominator);

            int v = tempoMap.front().denominator;

            for (auto& p : tempoMap)
            {
                if (p.timeSec > sec)
                    break;

                v = p.denominator;
            }

            return jmax (1, v);
        }

        // BPM médio ponderado pelo tempo no intervalo [startSec, endSec]:
        // o BPM constante que preservaria a duração total do trecho. Se não
        // houver nenhum nó dentro do intervalo, usa `fallbackBpm` (o BPM da
        // região, por exemplo), mantendo o comportamento de projetos antigos.
        double averageBpmInRange (double startSec, double endSec,
                                  double fallbackBpm = 0.0) const
        {
            startSec = jmax (0.0, startSec);
            endSec = jmax (startSec, endSec);
            const double span = endSec - startSec;

            if (span <= 1.0e-9)
                return jmax (1.0, bpmAt (startSec));

            bool anyNode = false;

            for (auto& p : tempoMap)
                if (p.timeSec >= startSec - 1.0e-9 && p.timeSec <= endSec + 1.0e-9)
                {
                    anyNode = true;
                    break;
                }

            if (! anyNode)
                return jmax (1.0, fallbackBpm > 0.0 ? fallbackBpm : bpmAt (startSec));

            double sum = 0.0;
            double current = jmax (1.0, bpmAt (startSec));
            double t = startSec;

            for (auto& p : tempoMap)
            {
                if (p.timeSec <= startSec + 1.0e-9)
                    continue;

                if (p.timeSec >= endSec - 1.0e-9)
                    break;

                sum += current * (p.timeSec - t);
                t = p.timeSec;
                current = jmax (1.0, p.bpm);
            }

            sum += current * (endSec - t);
            return jmax (1.0, sum / span);
        }

        String regionName (int id) const
        {
            for (auto& r : regions)
                if (r.id == id)
                    return r.name;

            return {};
        }

        // Nome de pasta seguro (usado para subpastas de região em Main/ArrangeView).
        static String sanitizeFolderName (String s, const String& fallback = "Regiao")
        {
            s = s.trim();
            if (s.isEmpty()) s = fallback;

            {
                String cleaned;
                for (int i = 0; i < s.length(); ++i)
                {
                    if (s[i] < 32)
                        cleaned += '_';
                    else
                        cleaned += s[i];
                }
                s = cleaned;
            }

            String out = s.replaceCharacter ('/', '_').replaceCharacter ('\\', '_').replaceCharacter (':', '_')
                          .replaceCharacter ('*', '_').replaceCharacter ('?', '_').replaceCharacter ('"', '_')
                          .replaceCharacter ('<', '_').replaceCharacter ('>', '_').replaceCharacter ('|', '_');

            if (out == "." || out == "..")
                out = "_" + out;   // componente de travessia, não pasta

            return out;
        }

        File resolveMedia (const String& path) const
        {
            if (path.isEmpty())
                return {};

            const String normalised = path.trim().replaceCharacter ('\\', '/');
            File direct (normalised);
            const bool absolute = File::isAbsolutePath (normalised);

            // Absoluto: o caminho direto manda. Relativo: a pasta do projeto
            // vem PRIMEIRO (o CWD do app não pode vencer com um homônimo).
            if (absolute && direct.existsAsFile())
                return direct;

            const String fileName = File::createFileWithoutCheckingPath (normalised).getFileName();

            if (projectDir.isEmpty())
                return direct;

            File root (projectDir);

            File rel = root.getChildFile (normalised);
            if (rel.existsAsFile())
                return rel;

            File byName = root.getChildFile (fileName);
            if (byName.existsAsFile())
                return byName;

            auto found = findMediaRecursive (root, fileName, 4);
            if (found.existsAsFile())
                return found;

            // Pastas vizinhas (um nível) — resolve projetos que foram movidos
            // mantendo os arquivos na pasta irmã.
            File parent = root.getParentDirectory();
            if (parent.isDirectory())
            {
                found = findMediaRecursive (parent, fileName, 1);

                if (found.existsAsFile())
                    return found;
            }

            // Não achou em lugar nenhum: devolve ancorado no projeto (relativo)
            // — nunca relativo ao CWD, que perderia a pasta de origem.
            return absolute ? direct : root.getChildFile (normalised);
        }

        int missingMediaCount() const
        {
            int n = 0;

            for (auto& c : clips)
                if (! c.isClick && ! c.isMidi && c.missing)
                    ++n;

            return n;
        }

        File regionFile() const { return File (projectDir).getChildFile (name + ".mr18"); }
    };

    inline String midiBytesToHex (const std::vector<uint8>& bytes)
    {
        String out;
        for (auto b : bytes)
            out += String::formatted ("%02X", (int) b);
        return out;
    }

    inline std::vector<uint8> midiHexToBytes (String hex)
    {
        std::vector<uint8> out;
        hex = hex.retainCharacters ("0123456789abcdefABCDEF");   // F0/F7 wrapper não persistido; aceita spaces no loader separado

        for (int i = 0; i + 1 < hex.length(); i += 2)
        {
            const int v = hex.substring (i, i + 2).getHexValue32();
            if (v < 0 || v > 255) break;
            out.push_back ((uint8) v);
        }
        return out;
    }

    //==========================================================================
    // Persistência `.mr18`
    inline XmlElement* trackToXml (const Track& t)
    {
        auto* x = new XmlElement ("track");
        x->setAttribute ("name", t.name);
        x->setAttribute ("colour", (int) t.colour);
        x->setAttribute ("armed", t.armed ? 1 : 0);
        x->setAttribute ("muted", t.muted ? 1 : 0);
        x->setAttribute ("solo", t.solo ? 1 : 0);
        x->setAttribute ("volumeDb", t.volumeDb);
        x->setAttribute ("pan", t.pan);
        x->setAttribute ("input", t.inputChannel);
        x->setAttribute ("output", t.outputChannel);
        x->setAttribute ("height", t.height);
        x->setAttribute ("folderDepth", t.folderDepth);
        x->setAttribute ("isFolder", t.isFolder ? 1 : 0);
        x->setAttribute ("folderId", t.folderId);
        x->setAttribute ("folderCollapsed", t.folderCollapsed ? 1 : 0);
        x->setAttribute ("isMidi", t.isMidi ? 1 : 0);
        x->setAttribute ("isMetronome", t.isMetronome ? 1 : 0);
        x->setAttribute ("inputMetro", t.inputMetronome ? 1 : 0);
        x->setAttribute ("midiOutput", t.midiOutput);
        x->setAttribute ("midiOutputId", t.midiOutputId);
        x->setAttribute ("midiChannel", t.midiChannel);
        x->setAttribute ("midiInputId", t.midiInputId);
        x->setAttribute ("midiInputChannel", t.midiInputChannel);
        x->setAttribute ("midiThru", t.midiThru ? 1 : 0);
        x->setAttribute ("midiInputAllSources", t.midiInputAllSources ? 1 : 0);
        x->setAttribute ("note", t.note);

        for (auto& m : t.midiSendMessages)
        {
            auto* sx = new XmlElement ("midiSend");
            sx->setAttribute ("time", m.timeSec);
            sx->setAttribute ("type", m.type);
            sx->setAttribute ("channel", m.channel);
            if (m.channelMask != 0)
                sx->setAttribute ("channelMask", m.channelMask);
            sx->setAttribute ("data1", m.data1);
            sx->setAttribute ("data2", m.data2);
            sx->setAttribute ("length", m.lengthSec);
            if (! m.sysEx.empty())
                sx->setAttribute ("sysEx", midiBytesToHex (m.sysEx));
            x->addChildElement (sx);
        }

        for (const auto& trig : t.sceneTriggers)
        {
            auto* sx = new XmlElement ("sceneTrigger");
            sx->setAttribute ("time", trig.timeSec);
            sx->setAttribute ("scene", trig.scene);
            x->addChildElement (sx);
        }

        return x;
    }

    inline XmlElement* clipToXml (const Clip& c)
    {
        auto* x = new XmlElement ("clip");
        x->setAttribute ("track", c.track);
        x->setAttribute ("position", c.positionSec);
        x->setAttribute ("length", c.lengthSec);
        x->setAttribute ("offset", c.offsetSec);
        x->setAttribute ("playRate", c.playRate);
        x->setAttribute ("fadeIn", c.fadeInSec);
        x->setAttribute ("fadeOut", c.fadeOutSec);
        x->setAttribute ("gain", c.gain);
        x->setAttribute ("pan", c.pan);
        x->setAttribute ("muted", c.muted ? 1 : 0);
        x->setAttribute ("loop", c.loop ? 1 : 0);
        x->setAttribute ("isClick", c.isClick ? 1 : 0);
        x->setAttribute ("isMidi", c.isMidi ? 1 : 0);
        x->setAttribute ("missing", c.missing ? 1 : 0);
        x->setAttribute ("file", c.file);
        x->setAttribute ("sourceFile", c.sourceFile);
        x->setAttribute ("name", c.name);
        return x;
    }

    inline bool save (const Data& d, const File& file)
    {
        XmlElement root ("mr18project");
        root.setAttribute ("version", 2);
        root.setAttribute ("name", d.name);
        root.setAttribute ("artist", d.artist);
        root.setAttribute ("genre", d.genre);
        root.setAttribute ("comment", d.comment);
        root.setAttribute ("bpm", d.bpm);
        root.setAttribute ("numerator", d.numerator);
        root.setAttribute ("denominator", d.denominator);
        root.setAttribute ("sampleRate", d.sampleRate);
        root.setAttribute ("bitDepth", d.bitDepth);
        root.setAttribute ("projectDir", d.projectDir);
        root.setAttribute ("clickUp", d.clickUp);
        root.setAttribute ("clickDown", d.clickDown);
        root.setAttribute ("regionEndAction", d.regionEndAction);
        root.setAttribute ("showMode", d.showMode ? 1 : 0);
        root.setAttribute ("showModeAllowedBusIds", d.showModeAllowedBusIds);

        for (auto& p : d.tempoMap)
        {
            auto* x = new XmlElement ("tempo");
            x->setAttribute ("time", p.timeSec);
            x->setAttribute ("bpm", p.bpm);
            x->setAttribute ("numerator", p.numerator);
            x->setAttribute ("denominator", p.denominator);
            root.addChildElement (x);
        }

        for (auto& t : d.tracks)  root.addChildElement (trackToXml (t));

        const File projectFolder (d.projectDir);

        for (auto& original : d.clips)
        {
            Clip c = original;

            if (c.file.isEmpty())
                c.file = c.sourceFile;

            // Para backup/outra máquina, `sourceFile` aponta para a mesma mídia usada
            // no clipe; nunca persiste pasta temporária separada. Mas mídia AUSENTE
            // mantém o sourceFile original (relativo ao projeto): é ele que permite
            // religar o arquivo depois, não um caminho ancorado no CWD.
            if (c.file.isNotEmpty() && File (c.file).existsAsFile())
                c.sourceFile = c.file;

            // Guarda caminhos relativos quando o arquivo está dentro da pasta
            // do projeto; assim o `.mr18` continua válido se a pasta for movida.
            if (projectFolder.isDirectory())
            {
                auto makeRelative = [&] (String& path)
                {
                    File f (path);

                    if (f == projectFolder)
                        path = ".";
                    else if (f.isAChildOf (projectFolder))
                        path = f.getRelativePathFrom (projectFolder);
                };

                makeRelative (c.file);
                makeRelative (c.sourceFile);
            }

            root.addChildElement (clipToXml (c));
        }

        // Cliques também relativos à pasta do projeto (backup/outra máquina).
        if (projectFolder.isDirectory())
        {
            auto makeRelative = [&] (const String& path)
            {
                File f (path);

                if (path.isNotEmpty() && f.isAChildOf (projectFolder))
                    return f.getRelativePathFrom (projectFolder);

                return path;
            };

            root.setAttribute ("clickUp", makeRelative (d.clickUp));
            root.setAttribute ("clickDown", makeRelative (d.clickDown));
        }

        for (auto& m : d.markers)
        {
            auto* x = new XmlElement ("marker");
            x->setAttribute ("id", m.id);
            x->setAttribute ("time", m.timeSec);
            x->setAttribute ("name", m.name);
            x->setAttribute ("isRegion", m.isRegion ? 1 : 0);
            x->setAttribute ("end", m.endSec);
            root.addChildElement (x);
        }

        for (auto& r : d.regions)
        {
            auto* x = new XmlElement ("region");
            x->setAttribute ("id", r.id);
            x->setAttribute ("start", r.startSec);
            x->setAttribute ("end", r.endSec);
            x->setAttribute ("name", r.name);
            x->setAttribute ("bpm", r.bpm);
            x->setAttribute ("colour", r.colour);
            x->setAttribute ("pauseAfterSec", jlimit (0, 999, r.pauseAfterSec));
            root.addChildElement (x);
        }

        {
            auto* sl = new XmlElement ("setlist");

            for (int id : d.setlist)
            {
                auto* e = new XmlElement ("entry");
                e->setAttribute ("region", id);
                e->setAttribute ("name", d.regionName (id));
                sl->addChildElement (e);
            }

            root.addChildElement (sl);
        }

        for (auto& e : d.midiEvents)
        {
            auto* x = new XmlElement ("midi");
            x->setAttribute ("track", e.track);
            x->setAttribute ("time", e.timeSec);
            x->setAttribute ("type", e.type);
            x->setAttribute ("channel", e.channel);
            if (e.channelMask != 0)
                x->setAttribute ("channelMask", e.channelMask);
            x->setAttribute ("data1", e.data1);
            x->setAttribute ("data2", e.data2);
            x->setAttribute ("length", e.lengthSec);
            if (! e.sysEx.empty())
                x->setAttribute ("sysEx", midiBytesToHex (e.sysEx));
            root.addChildElement (x);
        }

        return root.writeTo (file);
    }

    // resolveMediaFiles=false: só valida o XML, sem procurar mídia no disco.
    // Usado pelas verificações do saveProject (o resultado é descartado).
    inline bool load (Data& d, const File& file, bool resolveMediaFiles = true)
    {
        // Proteção contra XML profundamente aninhado: o parser (e o destrutor)
        // do JUCE são recursivos — um .mr18 hostil derrubaria o app só ao abrir.
        if (file.getSize() > 64 * 1024 * 1024)
            return false;

        {
            const String text = file.loadFileAsString();

            // Varredura em BYTES (UTF-8): text.length()/text[i] dentro do loop
            // eram O(n²) e dominavam o tempo de abrir/salvar projetos grandes.
            const char* bytes = text.toRawUTF8();
            const int byteLen = (int) text.getNumBytesAsUTF8();
            int depth = 0;

            auto findFrom = [bytes, byteLen] (const char* needle, int needleLen, int from) -> int
            {
                for (int i = juce::jmax (0, from); i + needleLen <= byteLen; ++i)
                    if (std::memcmp (bytes + i, needle, (size_t) needleLen) == 0)
                        return i;

                return -1;
            };

            for (int i = 0; i < byteLen; ++i)
            {
                if (bytes[i] != '<')
                    continue;

                if (i + 4 <= byteLen && std::memcmp (bytes + i, "<!--", 4) == 0)
                {
                    const int commentEnd = findFrom ("-->", 3, i + 4);
                    if (commentEnd < 0)
                        break;
                    i = commentEnd + 2;
                    continue;
                }

                if (i + 9 <= byteLen && std::memcmp (bytes + i, "<![CDATA[", 9) == 0)
                {
                    const int cdataEnd = findFrom ("]]>", 3, i + 9);
                    if (cdataEnd < 0)
                        break;
                    i = cdataEnd + 2;
                    continue;
                }

                // Fecha a tag respeitando aspas de atributos.
                int gt = i + 1;
                bool inQuotes = false;
                char quoteChar = 0;

                for (; gt < byteLen; ++gt)
                {
                    const char c = bytes[gt];

                    if (inQuotes)
                    {
                        if (c == quoteChar)
                            inQuotes = false;
                    }
                    else if (c == '"' || c == '\'')
                    {
                        inQuotes = true;
                        quoteChar = c;
                    }
                    else if (c == '>')
                    {
                        break;
                    }
                }

                if (gt >= byteLen)
                    break;

                if (i + 1 < byteLen && bytes[i + 1] == '/')
                {
                    if (depth > 0)
                        --depth;
                }
                else if (i + 1 < byteLen && bytes[i + 1] != '?' && bytes[i + 1] != '!')
                {
                    // Tag auto-fechada (<tag .../>) não abre nível.
                    int last = gt - 1;
                    while (last > i && bytes[last] == ' ')
                        --last;

                    if (last <= i || bytes[last] != '/')
                    {
                        if (++depth > 200)
                            return false;
                    }
                }

                i = gt;
            }
        }

        auto xml = parseXML (file);

        if (xml == nullptr || xml->getTagName() != "mr18project")
            return false;

        d = {};
        d.name = xml->getStringAttribute ("name", "Projeto");
        d.artist = xml->getStringAttribute ("artist");
        d.genre = xml->getStringAttribute ("genre");
        d.comment = xml->getStringAttribute ("comment");
        d.bpm = xml->getDoubleAttribute ("bpm", 120.0);

        if (std::isnan (d.bpm))   // NaN vindo de atributo inválido (ex.: bpm="nan")
            d.bpm = 120.0;

        d.bpm = jlimit (1.0, 1000.0, d.bpm);
        d.numerator = jlimit (1, 32, xml->getIntAttribute ("numerator", 4));
        d.denominator = jlimit (1, 32, xml->getIntAttribute ("denominator", 4));
        d.sampleRate = xml->getDoubleAttribute ("sampleRate", 48000.0);

        if (std::isnan (d.sampleRate) || d.sampleRate <= 0.0)
            d.sampleRate = 48000.0;
        d.bitDepth = xml->getIntAttribute ("bitDepth", 24);
        const String savedDir = xml->getStringAttribute ("projectDir");
        d.projectDir = file.getParentDirectory().getFullPathName();
        d.clickUp = xml->getStringAttribute ("clickUp");
        d.clickDown = xml->getStringAttribute ("clickDown");
        d.regionEndAction = jlimit (0, 3, xml->getIntAttribute ("regionEndAction", 0));
        d.showMode = xml->getBoolAttribute ("showMode", false);
        d.showModeAllowedBusIds = xml->getStringAttribute ("showModeAllowedBusIds");

        auto resolveSavedMedia = [&] (const String& path) -> File
        {
            if (path.isEmpty())
                return {};

            File direct (path);
            const bool absolutePath = File::isAbsolutePath (path);

            if (absolutePath && direct.existsAsFile())
                return direct;

            File inNewDir = File (d.projectDir).getChildFile (path);
            if (inNewDir.existsAsFile())
                return inNewDir;

            if (! absolutePath && direct.existsAsFile())
                return direct;

            if (savedDir.isNotEmpty() && savedDir != d.projectDir)
            {
                File inOldDir = File (savedDir).getChildFile (path);
                if (inOldDir.existsAsFile())
                    return inOldDir;
            }

            return d.resolveMedia (path);
        };

        for (auto* x : xml->getChildWithTagNameIterator ("tempo"))
        {
            double tempoBpm = x->getDoubleAttribute ("bpm", d.bpm);

            if (! (tempoBpm == tempoBpm))
                tempoBpm = d.bpm;

            d.tempoMap.push_back ({ x->getDoubleAttribute ("time"),
                                    jlimit (1.0, 1000.0, tempoBpm),
                                    jlimit (1, 32, x->getIntAttribute ("numerator", d.numerator)),
                                    jlimit (1, 32, x->getIntAttribute ("denominator", d.denominator)) });
        }

        for (auto* x : xml->getChildWithTagNameIterator ("track"))
        {
            Track t;
            t.name = x->getStringAttribute ("name", "Faixa");
            t.colour = (uint32) x->getIntAttribute ("colour", (int) 0xff4aa3d8);
            t.armed = x->getBoolAttribute ("armed");
            t.muted = x->getBoolAttribute ("muted");
            t.solo = x->getBoolAttribute ("solo");
            t.volumeDb = x->getDoubleAttribute ("volumeDb", 0.0);
            t.pan = x->getDoubleAttribute ("pan", 0.0);
            t.inputChannel = x->getIntAttribute ("input", 0);
            t.outputChannel = x->getIntAttribute ("output", 0);
            t.height = x->getDoubleAttribute ("height", 56.0);
            t.folderDepth = x->getIntAttribute ("folderDepth", 0);
            t.isFolder = x->getBoolAttribute ("isFolder");
            t.folderId = x->getIntAttribute ("folderId", -1);
            t.folderCollapsed = x->getBoolAttribute ("folderCollapsed");
            t.isMidi = x->getBoolAttribute ("isMidi");
            t.isMetronome = x->getBoolAttribute ("isMetronome");
            t.inputMetronome = x->getBoolAttribute ("inputMetro");
            t.midiOutput = x->getIntAttribute ("midiOutput", -1);
            t.midiOutputId = x->getStringAttribute ("midiOutputId");
            t.midiChannel = jlimit (1, 16, x->getIntAttribute ("midiChannel", 1));
            t.midiInputId = x->getStringAttribute ("midiInputId");
            t.midiInputChannel = jlimit (0, 16, x->getIntAttribute ("midiInputChannel", 0));
            t.midiThru = x->getBoolAttribute ("midiThru");
            t.midiInputAllSources = x->getBoolAttribute ("midiInputAllSources", true);

            for (auto* sx : x->getChildWithTagNameIterator ("midiSend"))
            {
                MidiEvent m;
                m.track = (int) d.tracks.size();
                m.timeSec = sx->getDoubleAttribute ("time", 0.0);
                m.type = jlimit (0, 7, sx->getIntAttribute ("type", 2));
                m.channel = jlimit (1, 16, sx->getIntAttribute ("channel", 1));
                m.channelMask = sx->getIntAttribute ("channelMask", 0);
                m.data1 = sx->getIntAttribute ("data1", 0);
                m.data2 = sx->getIntAttribute ("data2", 0);
                m.lengthSec = sx->getDoubleAttribute ("length", 0.0);
                const String sysEx = sx->getStringAttribute ("sysEx");
                if (sysEx.isNotEmpty())
                    m.sysEx = midiHexToBytes (sysEx);
                t.midiSendMessages.push_back (m);
            }

            for (auto* sx : x->getChildWithTagNameIterator ("sceneTrigger"))
            {
                PluginSceneTrigger trig;
                trig.timeSec = sx->getDoubleAttribute ("time", 0.0);
                trig.scene = sx->getIntAttribute ("scene", -1);

                if (trig.timeSec >= 0.0 && isPositiveAndBelow (trig.scene, kNumPluginScenes))
                    t.sceneTriggers.push_back (trig);
            }

            t.note = x->getStringAttribute ("note");
            d.tracks.push_back (t);
        }

        for (auto* x : xml->getChildWithTagNameIterator ("clip"))
        {
            Clip c;
            c.track = x->getIntAttribute ("track", 0);
            c.positionSec = x->getDoubleAttribute ("position", 0.0);
            c.lengthSec = x->getDoubleAttribute ("length", 0.0);
            c.offsetSec = x->getDoubleAttribute ("offset", 0.0);
            c.playRate = x->getDoubleAttribute ("playRate", 1.0);
            if (std::isnan (c.playRate) || c.playRate <= 0.0)
                c.playRate = 1.0;
            c.playRate = jlimit (0.01, 100.0, c.playRate);
            c.fadeInSec = x->getDoubleAttribute ("fadeIn", 0.0);
            c.fadeOutSec = x->getDoubleAttribute ("fadeOut", 0.0);
            c.gain = x->getDoubleAttribute ("gain", 1.0);
            c.pan = x->getDoubleAttribute ("pan", 0.0);
            c.muted = x->getBoolAttribute ("muted");
            c.loop = x->getBoolAttribute ("loop");
            c.isClick = x->getBoolAttribute ("isClick");
            c.isMidi = x->getBoolAttribute ("isMidi");
            c.missing = x->getBoolAttribute ("missing");
            c.file = x->getStringAttribute ("file");
            c.sourceFile = x->getStringAttribute ("sourceFile");
            c.name = x->getStringAttribute ("name");
            d.clips.push_back (c);
        }

        // Re-resolve a mídia contra a pasta atual do `.mr18` e a pasta antiga.
        for (auto& c : d.clips)
        {
            if (! resolveMediaFiles)   // verificação de salvamento: só o XML importa
                continue;

            if (c.isClick || c.isMidi)
                continue;

            const String original = c.file.isNotEmpty() ? c.file : c.sourceFile;
            File resolved = resolveSavedMedia (original);

            if (! resolved.existsAsFile() && c.sourceFile.isNotEmpty())
                resolved = resolveSavedMedia (c.sourceFile);

            if (resolved.existsAsFile())
                c.file = resolved.getFullPathName();

            c.missing = ! resolved.existsAsFile();
        }

        if (d.clickUp.isNotEmpty())
        {
            auto f = resolveSavedMedia (d.clickUp);

            if (f.existsAsFile())
                d.clickUp = f.getFullPathName();
        }

        if (d.clickDown.isNotEmpty())
        {
            auto f = resolveSavedMedia (d.clickDown);

            if (f.existsAsFile())
                d.clickDown = f.getFullPathName();
        }

        for (auto* x : xml->getChildWithTagNameIterator ("marker"))
            d.markers.push_back ({ x->getIntAttribute ("id"),
                                   x->getDoubleAttribute ("time"),
                                   x->getStringAttribute ("name"),
                                   x->getBoolAttribute ("isRegion"),
                                   x->getDoubleAttribute ("end", -1.0) });

        for (auto* x : xml->getChildWithTagNameIterator ("region"))
        {
            Region r;
            r.id = x->getIntAttribute ("id");
            r.startSec = x->getDoubleAttribute ("start");
            r.endSec = x->getDoubleAttribute ("end");
            r.name = x->getStringAttribute ("name");
            r.bpm = x->getDoubleAttribute ("bpm", d.bpm);
            r.colour = x->getIntAttribute ("colour", 0x4455a3d4);
            r.pauseAfterSec = jlimit (0, 999, x->getIntAttribute ("pauseAfterSec", 0));
            d.regions.push_back (r);
        }

        if (auto* sl = xml->getChildByName ("setlist"))
            for (auto* e : sl->getChildWithTagNameIterator ("entry"))
                d.setlist.push_back (e->getIntAttribute ("region"));

        for (auto* x : xml->getChildWithTagNameIterator ("midi"))
        {
            MidiEvent ev;
            ev.track = x->getIntAttribute ("track");
            ev.timeSec = x->getDoubleAttribute ("time");
            ev.type = x->getIntAttribute ("type");
            ev.channel = x->getIntAttribute ("channel", 1);
            ev.channelMask = x->getIntAttribute ("channelMask", 0);
            ev.data1 = x->getIntAttribute ("data1");
            ev.data2 = x->getIntAttribute ("data2");
            ev.lengthSec = x->getDoubleAttribute ("length");
            const String sysEx = x->getStringAttribute ("sysEx");
            if (sysEx.isNotEmpty())
                ev.sysEx = midiHexToBytes (sysEx);
            d.midiEvents.push_back (ev);
        }

        return true;
    }
}
