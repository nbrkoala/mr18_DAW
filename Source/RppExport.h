#pragma once

#include "AtomicFile.h"
#include "Project.h"
#include "MetronomeExport.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

// Exportação de um projeto MR18 para REAPER `.rpp`: faixas, itens/takes,
// fontes (WAVE/CLICK/MIDI), marcadores, regiões, playlist SWS e mapa de tempo.
// Espelha o formato lido por ReaperImport, então o arquivo também reimporta
// (round-trip) no próprio app. Caminhos de mídia saem relativos à pasta do
// `.rpp` quando o arquivo existe; clipes ausentes mantêm o caminho original.
struct RppExportSummary
{
    bool ok = false;
    int tracks = 0;
    int clips = 0;
    int regions = 0;
    int markers = 0;
    int copiedAudio = 0;
    int missingMedia = 0;
    juce::String error;
    juce::String destPath;
    juce::String audioFolder;
};

namespace RppExport
{
    inline juce::String fmtNum (double v)
    {
        if (v == 0.0)
            return "0";

        juce::String s (v, 15);

        while (s.endsWithChar ('0'))
            s = s.dropLastCharacters (1);

        if (s.endsWithChar ('.'))
            s = s.dropLastCharacters (1);

        return s.isEmpty() ? juce::String ("0") : s;
    }

    inline juce::String quoted (const juce::String& s)
    {
        juce::String out = s.replaceCharacter ('\n', ' ').replaceCharacter ('\r', ' ')
                               .replaceCharacter ('"', '\'');
        return "\"" + out + "\"";
    }

    // Caminho em RPP: ESCAPA aspas/barras (Reaper e o nosso importador
    // desescapam \" e \\). Trocar '"' por '\'' (como nos nomes) quebraria a
    // referência p/ arquivos reais com aspas no nome (ex.: take "1".wav).
    inline juce::String quotedPath (const juce::String& s)
    {
        juce::String out = s.replaceCharacter ('\n', ' ').replaceCharacter ('\r', ' ')
                            .replace ("\\", "\\\\").replace ("\"", "\\\"");
        return "\"" + out + "\"";
    }

    inline juce::String makeGuid()
    {
        auto& rnd = juce::Random::getSystemRandom();
        const uint32 a = (uint32) rnd.nextInt(), b = (uint32) rnd.nextInt();
        const uint32 c = (uint32) rnd.nextInt(), d = (uint32) rnd.nextInt();

        return juce::String::formatted ("{%08X-%04X-%04X-%04X-%08X%04X}",
                                        a, b & 0xffff, (c >> 16) & 0xffff,
                                        c & 0xffff, d, (b >> 16) & 0xffff);
    }

    inline juce::File uniqueChild (const juce::File& dir, const juce::String& fileName)
    {
        juce::File f = dir.getChildFile (fileName);

        if (! f.exists())
            return f;

        const juce::String stem = fileName.upToLastOccurrenceOf (".", false, false);
        const juce::String ext = fileName.fromLastOccurrenceOf (".", false, false);
        int n = 2;

        while (true)
        {
            f = dir.getChildFile (stem + "_" + juce::String (n++) + (ext.isNotEmpty() ? "." + ext : juce::String()));
            if (! f.exists()) break;
            if (n > 9999) break;
        }

        return f;
    }

    inline double bpmAtTime (const std::vector<Project::TempoPoint>& map, double t, double fallback)
    {
        double bpm = fallback;

        for (auto& p : map)
        {
            if (p.timeSec > t)
                break;

            bpm = p.bpm;
        }

        return bpm;
    }

    // Compassos (fractional) desde o início, integrando o mapa de tempo.
    inline double beatsAtTime (const std::vector<Project::TempoPoint>& map, double t, double fallback)
    {
        double beats = 0.0, segStart = 0.0, bpm = fallback;

        for (auto& p : map)
        {
            if (p.timeSec <= 0.0)
            {
                bpm = p.bpm;
                continue;
            }

            if (t <= p.timeSec)
                break;

            beats += (p.timeSec - segStart) * bpm / 60.0;
            segStart = p.timeSec;
            bpm = p.bpm;
        }

        beats += juce::jmax (0.0, t - segStart) * bpm / 60.0;
        return beats;
    }

    inline RppExportSummary exportProject (const Project::Data& input, const juce::File& destFileIn, bool copyMedia)
    {
        RppExportSummary summary;
        Project::Data d = input;

        if (d.tracks.empty() && d.clips.empty())
        {
            summary.error = juce::String::fromUTF8 ("Nada para exportar: o projeto não tem faixas nem clipes.");
            return summary;
        }

        juce::File dest = destFileIn;

        if (! dest.hasFileExtension ("rpp"))
            dest = dest.withFileExtension ("rpp");

        const juce::File destDir = dest.getParentDirectory();
        destDir.createDirectory();

        // Mapa de tempo ordenado (com ponto em 0 garantido p/ o TEMPOENVEX).
        std::vector<Project::TempoPoint> tempoMap = d.tempoMap;
        std::sort (tempoMap.begin(), tempoMap.end(),
                   [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });

        if (tempoMap.empty())
            tempoMap.push_back ({ 0.0, d.bpm, d.numerator, d.denominator });

        if (tempoMap.front().timeSec > 0.0)
            tempoMap.insert (tempoMap.begin(), { 0.0, tempoMap.front().bpm,
                                                  tempoMap.front().numerator,
                                                  tempoMap.front().denominator });

        const double baseBpm = tempoMap.front().bpm;
        const int baseNum = juce::jmax (1, tempoMap.front().numerator);
        const int baseDen = juce::jmax (1, tempoMap.front().denominator);

        //======================================================================
        // Mídia: resolve (e copia, se pedido) cada arquivo referenciado.
        auto resolveClipFile = [&] (const Project::Clip& c) -> juce::File
        {
            juce::File f;

            if (c.file.isNotEmpty())
                f = d.resolveMedia (c.file);

            if (! f.existsAsFile() && c.sourceFile.isNotEmpty())
                f = d.resolveMedia (c.sourceFile);

            return f;
        };

        if (copyMedia)
        {
            const juce::File audioDir = destDir.getChildFile ("Audio");

            if (! audioDir.isDirectory())
                audioDir.createDirectory();

            summary.audioFolder = audioDir.getFullPathName();

            int copyFailures = 0;
            std::map<juce::String, juce::String> copiedBySource;   // origem resolvida -> destino já copiado

            auto copyOne = [&] (juce::File& resolved, juce::String& absPath) -> bool
            {
                if (! resolved.existsAsFile())
                    return true;

                // Mesma origem em vários clipes (projeto fatiado): copia uma vez só.
                const juce::String srcKey = resolved.getFullPathName();
                auto found = copiedBySource.find (srcKey);

                if (found != copiedBySource.end())
                {
                    absPath = found->second;
                    resolved = juce::File (found->second);
                    return true;
                }

                const juce::File target = uniqueChild (audioDir, resolved.getFileName());

                if (resolved.copyFileTo (target))
                {
                    copiedBySource[srcKey] = target.getFullPathName();
                    absPath = target.getFullPathName();
                    resolved = target;
                    ++summary.copiedAudio;
                    return true;
                }

                return false;
            };

            for (auto& c : d.clips)
            {
                if (c.isClick || c.isMidi)
                    continue;

                auto f = resolveClipFile (c);

                if (f.existsAsFile())
                {
                    if (! copyOne (f, c.file))
                        ++copyFailures;

                    c.sourceFile = c.file;
                }
            }

            auto copyClick = [&] (juce::String& path)
            {
                if (path.isEmpty())
                    return;

                auto f = d.resolveMedia (path);

                if (! copyOne (f, path))
                    ++copyFailures;
            };

            copyClick (d.clickUp);
            copyClick (d.clickDown);

            if (copyFailures > 0)
                summary.error += juce::String::fromUTF8 ("Falha ao copiar ") + juce::String (copyFailures) + juce::String::fromUTF8 (" arquivo(s) de áudio (disco cheio ou permissão).");
        }

        // Token de caminho p/ o FILE do .rpp: relativo à pasta de destino
        // quando o arquivo existe; senão, o caminho original do projeto.
        auto pathToken = [&] (const Project::Clip& c) -> juce::String
        {
            const juce::File f = resolveClipFile (c);

            if (f.existsAsFile())
                return f.getRelativePathFrom (destDir).replaceCharacter ('\\', '/');

            const juce::String src = c.sourceFile.isNotEmpty() ? c.sourceFile : c.file;
            return src.replaceCharacter ('\\', '/');
        };

        auto clickToken = [&] (const juce::String& path) -> juce::String
        {
            if (path.isEmpty())
                return {};

            const juce::File f = d.resolveMedia (path);

            if (f.existsAsFile())
                return f.getRelativePathFrom (destDir).replaceCharacter ('\\', '/');

            return path.replaceCharacter ('\\', '/');
        };

        const juce::String clickUpTok = clickToken (d.clickUp);
        const juce::String clickDownTok = clickToken (d.clickDown);
        const bool hasClickSamples = clickUpTok.isNotEmpty() && clickDownTok.isNotEmpty();

        //======================================================================
        // Monta o texto do .rpp.
        juce::StringArray out;
        auto line = [&] (const juce::String& s) { out.add (s); };

        const long long stamp = juce::Time::getCurrentTime().toMilliseconds() / 1000;

        line ("<REAPER_PROJECT 0.1 \"MR18 DAW " + juce::String (MR18_VERSION) + "\" " + juce::String (stamp));
        line ("  RECORD_PATH \"\" \"\"");
        line ("  SAMPLERATE " + fmtNum (d.sampleRate > 0.0 ? d.sampleRate : 48000.0) + " 0 0");
        line ("  TEMPO " + fmtNum (baseBpm) + " " + juce::String (baseNum) + " " + juce::String (baseDen));
        line ("  PANLAW 1");
        line ("  PANMODE 3");

        if (hasClickSamples)
        {
            line ("  <METRONOME 6 2");
            line ("    VOL 1 1");
            line ("    SAMPLES " + quotedPath (clickUpTok) + " " + quotedPath (clickDownTok));
            line ("  >");
        }

        // ---- Mapa de tempo ----
        line ("  <TEMPOENVEX");
        line ("    ACT 1 -1");
        line ("    VIS 1 0 1");
        line ("    LANEHEIGHT 0 0");
        line ("    ARM 0");
        line ("    DEFSHAPE 1 -1 -1");

        for (auto& p : tempoMap)
        {
            juce::String pt = "    PT " + fmtNum (p.timeSec) + " " + fmtNum (p.bpm) + " 1";

            const int num = juce::jlimit (1, 65535, p.numerator), den = juce::jlimit (1, 32767, p.denominator);   // (den<<16)|num sem overflow

            if (num != baseNum || den != baseDen)
                pt += " " + juce::String ((den << 16) | num) + " 0";

            line (pt);
        }

        line ("  >");

        // ---- Marcadores e regiões (IDs únicos, como no Reaper) ----
        std::set<int> usedIds;
        auto allocId = [&] (int want)
        {
            int id = juce::jlimit (1, 1000000000, want);   // teto longe de INT_MAX: ++id não estoura

            while (usedIds.count (id) != 0)
                ++id;

            usedIds.insert (id);
            return id;
        };

        for (auto& m : d.markers)
        {
            if (m.isRegion || m.name.isEmpty())
                continue;

            const int id = allocId (m.id);
            line ("  MARKER " + juce::String (id) + " " + fmtNum (m.timeSec) + " "
                  + quoted (m.name) + " 0 0 1 B " + makeGuid() + " 0");
            ++summary.markers;
        }

        std::vector<int> regionIds (d.regions.size(), 0);

        for (size_t i = 0; i < d.regions.size(); ++i)
        {
            auto& r = d.regions[i];
            const int id = allocId (r.id);
            regionIds[i] = id;

            juce::String rname = r.name.trim();
            if (rname.isEmpty())
                rname = "Region " + juce::String (id);

            const juce::String colTok = juce::String ((int) r.colour);
            line ("  MARKER " + juce::String (id) + " " + fmtNum (r.startSec) + " "
                  + quoted (rname) + " 1 " + colTok + " 1 B " + makeGuid() + " 0");
            line ("  MARKER " + juce::String (id) + " " + fmtNum (juce::jmax (r.endSec, r.startSec)) + " \"\" 1 "
                  + colTok + " 1 B " + makeGuid() + " 0");
            ++summary.regions;
        }

        // ---- Playlist de regiões (SWS): ordem do Modo Show ----
        if (! d.setlist.empty())
        {
            juce::String plName = d.name.trim();
            if (plName.isEmpty())
                plName = "Setlist";

            line ("  <S&M_RGN_PLAYLIST " + quoted (plName) + " 1");

            for (int rid : d.setlist)
            {
                int mapped = -1;

                for (size_t i = 0; i < d.regions.size(); ++i)
                    if (d.regions[i].id == rid)
                        mapped = regionIds[i];

                if (mapped > 0)
                    line ("    " + juce::String (0x40000000 | mapped) + " 1");
            }

            line ("  >");
        }

        // Eventos MIDI ordenados p/ os itens MIDI.
        std::vector<Project::MidiEvent> midiEvents = d.midiEvents;
        std::sort (midiEvents.begin(), midiEvents.end(),
                   [] (const Project::MidiEvent& a, const Project::MidiEvent& b) { return a.timeSec < b.timeSec; });

        constexpr int kPpq = 960;
        auto ticksAt = [&] (double t) -> long long
        {
            return (long long) std::llround (beatsAtTime (tempoMap, t, baseBpm) * (double) kPpq);
        };

        //----------------------------------------------------------------------
        // Faixas + itens
        int itemSeq = 1;

        for (size_t ti = 0; ti < d.tracks.size(); ++ti)
        {
            const auto& tr = d.tracks[ti];
            const int nextDepth = (ti + 1 < d.tracks.size()) ? d.tracks[ti + 1].folderDepth : 0;
            int isbus = 0;

            if (nextDepth > tr.folderDepth)
                isbus = 1;
            else if (tr.folderDepth > nextDepth)
                isbus = 2;

            const juce::String guid = makeGuid();

            line ("  <TRACK " + guid);
            line ("    NAME " + quoted (tr.name.isEmpty() ? juce::String ("Faixa " + juce::String ((int) ti + 1)) : tr.name));

            if ((tr.colour & 0xffffffu) != 0)
                line ("    PEAKCOL " + juce::String ((int) (tr.colour & 0xffffffu)));

            const double vol = juce::jmax (1.0e-6, std::pow (10.0, tr.volumeDb / 20.0));
            line ("    VOLPAN " + fmtNum (vol) + " " + fmtNum (juce::jlimit (-1.0, 1.0, tr.pan)) + " -1 -1 1");
            line ("    MUTESOLO " + juce::String (tr.muted ? 1 : 0) + " " + juce::String (tr.solo ? 1 : 0) + " 0");
            line ("    ISBUS " + juce::String (isbus) + " 0");

            const int recIn = tr.inputChannel >= 0 ? tr.inputChannel + 1 : 0;
            line ("    REC " + juce::String (tr.armed ? 1 : 0) + " " + juce::String (recIn) + " 1 0 0 0 0 0");

            if (tr.height > 0.0)
                line ("    TRACKHEIGHT " + juce::String ((int) juce::roundToInt (tr.height)) + " 0 0 0 0 0");

            const bool mainSend = tr.outputChannel == Project::kOutputMaster;
            line ("    MAINSEND " + juce::String (mainSend ? 1 : 0) + " 0");

            if (mainSend)
                line ("    HWOUT 0 0 1 0 0 0 0 -1:U -1");
            else if (tr.outputChannel >= 0)
                line ("    HWOUT " + juce::String (tr.outputChannel + 1) + " 0 1 0 0 0 0 -1:U -1");

            line ("    TRACKID " + guid);
            line ("    <FXCHAIN");
            line ("      SHOW 0");
            line ("      LASTSEL 0");
            line ("      DOCKED 0");
            line ("    >");

            // Clipes desta faixa, em ordem de posição.
            std::vector<const Project::Clip*> clips;

            for (auto& c : d.clips)
                if (c.track == (int) ti)
                    clips.push_back (&c);

            std::sort (clips.begin(), clips.end(),
                       [] (const Project::Clip* a, const Project::Clip* b) { return a->positionSec < b->positionSec; });

            for (const Project::Clip* cp : clips)
            {
                const auto& c = *cp;
                ++summary.clips;

                juce::String itemName = c.name.trim();
                if (itemName.isEmpty())
                    itemName = c.isMidi ? "MIDI" : (c.isClick ? "Click" : juce::File (c.sourceFile).getFileName());

                const double len = juce::jmax (0.001, c.lengthSec);

                line ("    <ITEM");
                line ("      POSITION " + fmtNum (c.positionSec));
                line ("      LENGTH " + fmtNum (len));
                line ("      LOOP " + juce::String (c.loop ? 1 : 0));
                line ("      ALLTAKES 0");
                line ("      FADEIN 1 " + fmtNum (juce::jmax (0.0, c.fadeInSec)) + " 0");
                line ("      FADEOUT 1 " + fmtNum (juce::jmax (0.0, c.fadeOutSec)) + " 0");
                line ("      MUTE " + juce::String (c.muted ? 1 : 0) + " 0");
                line ("      NAME " + quoted (itemName));
                const juce::String iguid = makeGuid();
                line ("      IGUID " + iguid);
                line ("      IID " + juce::String (itemSeq++));
                line ("      <TAKE");
                line ("        NAME " + quoted (itemName));
                line ("        VOLPAN " + fmtNum (c.gain) + " " + fmtNum (juce::jlimit (-1.0, 1.0, c.pan)) + " 1 -1");
                line ("        MUTE " + juce::String (c.muted ? 1 : 0) + " 0");
                line ("        SOFFS " + fmtNum (c.offsetSec));
                line ("        PLAYRATE " + fmtNum (c.playRate > 0.0 ? c.playRate : 1.0) + ((c.playRate > 0.0 && c.playRate != 1.0) ? " 0 0 -1 0.0025" : " 1 0 -1 0.0025"));
                line ("        SEL 1");
                line ("        GUID " + makeGuid());

                if (c.isClick)
                {
                    int num = baseNum, den = baseDen;

                    for (auto& p : tempoMap)
                    {
                        if (p.timeSec > c.positionSec)
                            break;

                        num = juce::jmax (1, p.numerator);
                        den = juce::jmax (1, p.denominator);
                    }

                    line ("        <SOURCE CLICK");
                    line ("          BPM " + fmtNum (bpmAtTime (tempoMap, c.positionSec, baseBpm)));
                    line ("          BPI " + juce::String (num) + " " + juce::String (den));
                    line ("          MULT 1");

                    if (hasClickSamples)
                        line ("          SAMPLES " + quotedPath (clickUpTok) + " " + quotedPath (clickDownTok));

                    line ("        >");
                }
                else if (c.isMidi)
                {
                    line ("        <SOURCE MIDI");
                    line ("          PPQ " + juce::String (kPpq));

                    const double clipTicks0 = (double) ticksAt (c.positionSec);
                    long long prevTick = 0;

                    for (auto& ev : midiEvents)
                    {
                        if (ev.track != (int) ti)
                            continue;

                        const double endSec = c.positionSec + len;

                        // Intervalo semiaberto [início, fim): evento na divisa
                        // pertence ao clipe que começa ali (não sai duplicado).
                        if (ev.timeSec < c.positionSec - 1.0e-6 || ev.timeSec >= endSec - 1.0e-6)
                            continue;

                        long long tick = (long long) std::llround ((double) ticksAt (ev.timeSec) - clipTicks0);
                        tick = juce::jmax (prevTick, tick);
                        const long long delta = tick - prevTick;
                        prevTick = tick;

                        const int ch = juce::jlimit (0, 15, ev.channel - 1);
                        juce::String evLine = "          E " + juce::String (delta) + " ";

                        switch (ev.type)
                        {
                            case 0: evLine += juce::String::formatted ("%X", 0x90 | ch); break;   // note on
                            case 1: evLine += juce::String::formatted ("%X", 0x80 | ch); break;   // note off
                            case 2: evLine += juce::String::formatted ("%X", 0xb0 | ch); break;   // CC
                            case 3: evLine += juce::String::formatted ("%X", 0xc0 | ch); break;   // program
                            default: continue;
                        }

                        evLine += " " + juce::String (juce::jlimit (0, 127, ev.data1))
                                + " " + juce::String (juce::jlimit (0, 127, ev.data2));
                        line (evLine);
                    }

                    line ("        >");
                }
                else
                {
                    const juce::String tok = pathToken (c);

                    if (tok.isNotEmpty())
                    {
                        line ("        <SOURCE WAVE");
                        line ("          FILE " + quotedPath (tok));
                        line ("        >");
                    }
                }

                line ("      >");   // TAKE
                line ("    >");     // ITEM
            }

            line ("  >");           // TRACK
        }

        // Faixa CLICK só no projeto exportado. Renderização no mesmo intervalo
        // exato, sem contagem inicial/final, pré-roll, post-roll ou alteração
        // do projeto original. `copyMedia=false` não desativa esta saída.
        const double clickLengthSec = juce::jmax (0.0, d.lengthSeconds());
        const double clickSampleRate = d.sampleRate > 0.0 ? d.sampleRate : 48000.0;

        if (clickLengthSec > 1.0e-6)
        {
            const juce::File audioDir = destDir.getChildFile ("Audio");
            audioDir.createDirectory();

            const juce::File clickFile = uniqueChild (audioDir, "CLICK.wav");
            const juce::int64 clickSamples = (juce::int64) std::ceil (clickLengthSec * clickSampleRate);

            if (! MetronomeExport::renderClickWav (clickFile, d, 0.0, clickLengthSec, clickSampleRate,
                                                   24, juce::File(), 1.0f, clickSamples))
            {
                summary.error = juce::String::fromUTF8 ("Falha ao renderizar a trilha CLICK de metrônomo.");
                return summary;
            }

            const juce::String clickTok = clickFile.getRelativePathFrom (destDir).replaceCharacter ('\\', '/');
            const juce::String clickGuid = makeGuid();
            const juce::String clickItemGuid = makeGuid();
            const juce::String clickTakeGuid = makeGuid();

            line ("  <TRACK " + clickGuid);
            line ("    NAME \"CLICK\"");
            line ("    VOLPAN 1 0 -1 -1 1");
            line ("    MUTESOLO 0 0 0");
            line ("    ISBUS 0 0");
            line ("    MAINSEND 1 0");
            line ("    <FXCHAIN");
            line ("      SHOW 0");
            line ("      LASTSEL 0");
            line ("      DOCKED 0");
            line ("    >");
            line ("    <ITEM");
            line ("      POSITION 0");
            line ("      LENGTH " + fmtNum (clickLengthSec));
            line ("      LOOP 0");
            line ("      ALLTAKES 0");
            line ("      FADEIN 1 0 0");
            line ("      FADEOUT 1 0 0");
            line ("      MUTE 0 0");
            line ("      NAME \"CLICK\"");
            line ("      IGUID " + clickItemGuid);
            line ("      IID " + juce::String (itemSeq++));
            line ("      <TAKE");
            line ("        NAME \"CLICK\"");
            line ("        VOLPAN 1 0 1 -1");
            line ("        MUTE 0 0");
            line ("        SOFFS 0");
            line ("        PLAYRATE 1 1 0 -1 0.0025");
            line ("        SEL 1");
            line ("        GUID " + clickTakeGuid);
            line ("        <SOURCE WAVE");
            line ("          FILE " + quotedPath (clickTok));
            line ("        >");
            line ("      >");   // TAKE
            line ("    >");     // ITEM
            line ("  >");       // TRACK CLICK
        }

        line (">");

        for (auto& c : d.clips)
        {
            if (c.isClick || c.isMidi)
                continue;

            if (! resolveClipFile (c).existsAsFile())
                ++summary.missingMedia;
        }

        summary.tracks = (int) d.tracks.size();

        juce::String text;

        for (auto& l : out)
            text << l << "\n";

        const juce::File temp = dest.getSiblingFile (dest.getFileName() + ".tmp");
        if (temp.existsAsFile() && ! temp.deleteFile())
        {
            summary.error = juce::String::fromUTF8 ("Não foi possível preparar output temporário .rpp.");
            return summary;
        }

        if (! temp.replaceWithText (text))
        {
            temp.deleteFile();
            summary.error = juce::String::fromUTF8 ("Não foi possível salvar o .rpp.");
            return summary;
        }

        if (! AtomicFile::renameReplace (temp, dest))
        {
            temp.deleteFile();
            summary.error = juce::String::fromUTF8 ("Não foi possível salvar o .rpp.");
            return summary;
        }

        summary.ok = true;
        summary.destPath = dest.getFullPathName();
        return summary;
    }
}
