#pragma once

#include "Utf8Trans.h"
#include "XAirParams.h"
#include "Project.h"
#include <juce_core/juce_core.h>
#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <cmath>

#if JUCE_MAC
// Implementado em MacAlias.mm (Foundation).
std::string resolveMacAliasPath (const char* utf8Path);
#endif

// Importador de projeto Reaper `.rpp` (com dados SWS embutidos).
// Lê a árvore por blocos: faixas, itens/takes, fontes (WAVE/MP3/VIDEO/CLICK/MIDI),
// posição/comprimento/offset/playrate/fades, mapa de tempo, marcadores, regiões
// e playlist de regiões SWS (`S&M_RGN_PLAYLIST`).
namespace ReaperImport
{
    // Segue symlinks e aliases do macOS até o arquivo real.
    inline File resolveProjectFile (const File& input)
    {
        File f = input;

        for (int i = 0; i < 8; ++i)
        {
            auto target = f.getLinkedTarget();

            if (target != f && target != File())
            {
                f = target;
                continue;
            }

           #if JUCE_MAC
            auto alias = resolveMacAliasPath (f.getFullPathName().toRawUTF8());

            if (! alias.empty())
            {
                File af (String::fromUTF8 (alias.c_str()));

                if (af != f && af.existsAsFile())
                {
                    f = af;
                    continue;
                }
            }
           #endif

            break;
        }

        return f;
    }

    // Divide uma linha respeitando aspas. Mantém tokens vazios (`""`).
    inline StringArray tokenize (const String& line)
    {
        StringArray out;
        String cur;
        bool inQuotes = false;
        bool started = false;

        for (int i = 0; i < line.length(); ++i)
        {
            const auto c = line[i];

            if (inQuotes && c == '\\' && i + 1 < line.length()
                && (line[i + 1] == '"' || line[i + 1] == '\\'))
            {
                cur += line[++i];   // escape do RPP: \" e \\ viram o caractere literal
                started = true;
                continue;
            }

            if (c == '"')
            {
                inQuotes = ! inQuotes;
                started = true;
                continue;
            }

            if (! inQuotes && (c == ' ' || c == '\t'))
            {
                if (started)
                {
                    out.add (cur);
                    cur.clear();
                    started = false;
                }
            }
            else
            {
                cur += c;
                started = true;
            }
        }

        if (started)
            out.add (cur);

        return out;
    }

    inline File resolveAudioFile (const String& raw, const String& projectDir)
    {
        Project::Data tmp;
        tmp.projectDir = projectDir;
        return tmp.resolveMedia (raw);
    }

    //==========================================================================
    inline Project::Data parse (const File& input)
    {
        Project::Data d;

        const File rpp = resolveProjectFile (input);

        if (! rpp.existsAsFile())
            return d;

        MemoryBlock mb;

        if (! rpp.loadFileAsData (mb))
            return d;

        if (mb.getSize() > 0x7ffff000)
            return d;   // >2 GiB: o cast (int) do fromUTF8 estouraria

        String text = String::fromUTF8 ((const char*) mb.getData(), (int) mb.getSize());

        if (text.isNotEmpty() && text[0] == 0xfeff)
            text = text.substring (1);

        StringArray lines;
        lines.addLines (text);

        d.name = rpp.getFileNameWithoutExtension();
        d.projectDir = rpp.getParentDirectory().getFullPathName();
        d.bitDepth = 24;

        std::vector<String> stack;
        std::vector<String> sourceTypes;
        std::map<int, Project::Region> openRegions;
        std::vector<Project::Region> closedRegions;

        Project::Clip curClip;
        Project::Clip takeClip;
        std::vector<Project::Clip> takes;
        std::vector<bool> takeSelected;
        std::vector<bool> takeHasPlayRate;

        Project::Track curTrack;
        int curTrackIndex = -1;
        int currentFolderDepth = 0;
        int curFolderDelta = 0;

        bool inItem = false;
        bool inTake = false;
        bool inPlaylist = false;
        bool takeIsSelected = false;
        bool curTakeHasPlayRate = false;
        bool gotBaseTempo = false;

        std::map<String, File> mediaCache;

        auto resolveMedia = [&] (const String& path) -> File
        {
            auto it = mediaCache.find (path);

            if (it != mediaCache.end())
                return it->second;

            auto f = d.resolveMedia (path);
            mediaCache[path] = f;
            return f;
        };

        auto finishTrack = [&]
        {
            if (curTrackIndex < 0)
                return;

            if (curTrack.name.isEmpty())
                curTrack.name = "Faixa " + String (curTrackIndex + 1);

            curTrack.folderDepth = currentFolderDepth;
            d.tracks[(size_t) curTrackIndex] = curTrack;
            currentFolderDepth = jmax (0, currentFolderDepth + curFolderDelta);
            curTrackIndex = -1;
        };

        auto finishClip = [&]
        {
            if (! inItem)
                return;

            // Se o item tem takes, escolhe o take selecionado (ou o primeiro).
            if (! takes.empty())
            {
                int chosen = 0;

                for (size_t i = 0; i < takes.size(); ++i)
                    if (i < takeSelected.size() && takeSelected[i])
                    {
                        chosen = (int) i;
                        break;
                    }

                auto& tk = takes[(size_t) chosen];

                curClip.sourceFile = tk.sourceFile;
                curClip.offsetSec = tk.offsetSec;

                // PLAYRATE do take só vale se declarado nele; senão vale o do item.
                if (chosen < (int) takeHasPlayRate.size () && takeHasPlayRate[(size_t) chosen])
                    curClip.playRate = tk.playRate;
                curClip.gain = tk.gain;
                curClip.pan = tk.pan;
                curClip.muted = tk.muted;
                curClip.isClick = curClip.isClick || tk.isClick;
                curClip.isMidi = curClip.isMidi || tk.isMidi;

                if (curClip.name.isEmpty() || tk.name.isNotEmpty())
                    curClip.name = tk.name;
            }

            if (curClip.isClick || curClip.isMidi || curClip.sourceFile.isNotEmpty())
            {
                if (curClip.name.isEmpty())
                {
                    if (curClip.sourceFile.isNotEmpty())
                        curClip.name = File::createFileWithoutCheckingPath (curClip.sourceFile).getFileName();
                    else if (curClip.isMidi)
                        curClip.name = "MIDI";
                    else
                        curClip.name = "Click";
                }

                if (curClip.lengthSec <= 0.0)
                    curClip.lengthSec = 0.001;

                if (curClip.sourceFile.isNotEmpty())
                {
                    File resolved = resolveMedia (curClip.sourceFile);
                    curClip.file = resolved.getFullPathName();
                    curClip.missing = ! resolved.existsAsFile();
                }

                d.clips.push_back (curClip);
            }

            inItem = false;
            takes.clear();
            takeSelected.clear();
        };

        for (auto& rawLine : lines)
        {
            String t = rawLine.trim();

            if (t.isEmpty())
                continue;

            // ---- abre bloco ----
            if (t.startsWithChar ('<'))
            {
                String tag = t.substring (1).upToFirstOccurrenceOf (" ", false, false).trim();
                stack.push_back (tag);

                if (tag == "TRACK")
                {
                    finishTrack();
                    curTrack = {};
                    curTrackIndex = (int) d.tracks.size();
                    curTrack.inputChannel = Project::kInputOff;
                    curTrack.armed = false;
                    curTrack.outputChannel = jlimit (0, kNumChannels - 1, curTrackIndex);
                    curTrack.height = 56.0;
                    curFolderDelta = 0;
                    d.tracks.push_back (curTrack);
                }
                else if (tag == "ITEM")
                {
                    finishClip();
                    curClip = {};
                    curClip.track = jmax (0, curTrackIndex);
                    inItem = true;
                    takes.clear();
                    takeSelected.clear();
                    takeHasPlayRate.clear();
                }
                else if (tag == "TAKE")
                {
                    inTake = true;
                    takeIsSelected = false;
                    curTakeHasPlayRate = false;
                    takeClip = {};
                    takeClip.track = curClip.track;
                    takeClip.positionSec = curClip.positionSec;
                    takeClip.lengthSec = curClip.lengthSec;
                    takeClip.fadeInSec = curClip.fadeInSec;
                    takeClip.fadeOutSec = curClip.fadeOutSec;
                    takeClip.loop = curClip.loop;
                }
                else if (tag == "SOURCE")
                {
                    const String type = t.substring (7).trim();
                    sourceTypes.push_back (type);

                    if (type == "CLICK")
                    {
                        curClip.isClick = true;

                        if (inTake)
                            takeClip.isClick = true;
                    }
                    else if (type == "MIDI")
                    {
                        curClip.isMidi = true;

                        if (inTake)
                            takeClip.isMidi = true;
                    }
                }
                else if (tag == "S&M_RGN_PLAYLIST")
                {
                    inPlaylist = true;
                }

                continue;
            }

            // ---- fecha bloco ----
            if (t == ">")
            {
                if (! stack.empty())
                {
                    String tag = stack.back();
                    stack.pop_back();

                    if (tag == "ITEM")
                        finishClip();
                    else if (tag == "TAKE")
                    {
                        takes.push_back (takeClip);
                        takeSelected.push_back (takeIsSelected);
                        takeHasPlayRate.push_back (curTakeHasPlayRate);
                        inTake = false;
                    }
                    else if (tag == "SOURCE")
                    {
                        if (! sourceTypes.empty())
                            sourceTypes.pop_back();
                    }
                    else if (tag == "S&M_RGN_PLAYLIST")
                        inPlaylist = false;
                    else if (tag == "TRACK")
                        finishTrack();
                }

                continue;
            }

            StringArray tok = tokenize (t);

            if (tok.isEmpty())
                continue;

            const String key = tok[0];
            const String block = stack.empty() ? String() : stack.back();

            // ---- topo do projeto ----
            if (block == "REAPER_PROJECT")
            {
                if (key == "TEMPO" && tok.size() >= 4 && ! gotBaseTempo)
                {
                    d.bpm = tok[1].getDoubleValue();
                    d.numerator = jmax (1, tok[2].getIntValue());
                    d.denominator = jmax (1, tok[3].getIntValue());
                    gotBaseTempo = true;
                }
                else if (key == "SAMPLERATE" && tok.size() >= 2)
                {
                    const double sr = tok[1].getDoubleValue();

                    if (sr > 0.0)
                        d.sampleRate = sr;
                }
                else if (key == "MARKER" && tok.size() >= 5)
                {
                    const int id = tok[1].getIntValue();
                    const double time = tok[2].getDoubleValue();
                    const String name = tok[3];
                    const bool isRegion = tok[4].getIntValue() != 0;

                    if (! isRegion)
                    {
                        if (name.isNotEmpty())
                        {
                            Project::Marker m;
                            m.id = id;
                            m.timeSec = time;
                            m.name = name;
                            m.isRegion = false;
                            d.markers.push_back (m);
                        }
                    }
                    else if (name.isNotEmpty())
                    {
                        Project::Region r;
                        r.id = id;
                        r.startSec = time;
                        r.endSec = -1.0;
                        r.name = name;
                        r.bpm = d.bpm;
                        openRegions[id] = r;
                    }
                    else
                    {
                        auto it = openRegions.find (id);

                        if (it != openRegions.end())
                        {
                            auto r = it->second;
                            r.endSec = time;
                            closedRegions.push_back (r);
                            openRegions.erase (it);
                        }
                    }
                }
            }

            // ---- mapa de tempo ----
            if (block == "TEMPOENVEX" && key == "PT" && tok.size() >= 3)
            {
                Project::TempoPoint p;
                p.timeSec = tok[1].getDoubleValue();
                p.bpm = tok[2].getDoubleValue();
                p.numerator = d.numerator > 0 ? d.numerator : 4;
                p.denominator = d.denominator > 0 ? d.denominator : 4;

                // Campo 4 = (denominador << 16) + numerador; 0 = sem troca.
                if (tok.size() >= 5)
                {
                    const int sig = tok[4].getIntValue();

                    if (sig != 0)
                    {
                        const int num = sig & 0xffff;
                        const int den = (sig >> 16) & 0xffff;

                        if (num > 0 && den > 0)
                        {
                            p.numerator = num;
                            p.denominator = den;
                        }
                    }
                }

                d.tempoMap.push_back (p);
            }

            // ---- faixa ----
            if (block == "TRACK")
            {
                if (key == "NAME" && tok.size() >= 2)
                {
                    curTrack.name = tok[1];
                }
                else if (key == "VOLPAN" && tok.size() >= 3)
                {
                    const double vol = jmax (1.0e-6, tok[1].getDoubleValue());
                    curTrack.volumeDb = 20.0 * std::log10 (vol);
                    curTrack.pan = jlimit (-1.0, 1.0, tok[2].getDoubleValue());
                }
                else if (key == "MUTESOLO" && tok.size() >= 3)
                {
                    curTrack.muted = tok[1].getIntValue() != 0;
                    curTrack.solo = tok[2].getIntValue() != 0;
                }
                else if (key == "REC" && tok.size() >= 3)
                {
                    const int in = tok[2].getIntValue();
                    curTrack.inputChannel = (in >= 1 && in <= kNumChannels)
                                                ? in - 1
                                                : Project::kInputOff;
                }
                else if (key == "HWOUT" && tok.size() >= 2)
                {
                    const int hw = tok[1].getIntValue();

                    if (hw >= 1 && hw <= kNumChannels)
                        curTrack.outputChannel = hw - 1;
                    else if (hw == 0)
                        curTrack.outputChannel = Project::kOutputMaster;
                    // hw < 0: mantém o retorno USB do índice da faixa
                }
                else if (key == "PEAKCOL" && tok.size() >= 2)
                {
                    const uint32 rgb = ((uint32) tok[1].getIntValue()) & 0xffffff;

                    if (rgb != 0)
                        curTrack.colour = 0xff000000u | rgb;
                }
                else if (key == "TRACKHEIGHT" && tok.size() >= 2)
                {
                    const int h = tok[1].getIntValue();

                    if (h > 0)
                        curTrack.height = (double) jlimit (32, 120, h);
                }
                else if (key == "ISBUS" && tok.size() >= 2)
                {
                    const int bus = tok[1].getIntValue();
                    curFolderDelta = (bus == 1 ? 1 : (bus == 2 ? -1 : 0));
                }
            }

            // ---- item / take ----
            if (block == "ITEM" || block == "TAKE")
            {
                if (key == "POSITION" && tok.size() >= 2)
                    curClip.positionSec = tok[1].getDoubleValue();
                else if (key == "LENGTH" && tok.size() >= 2)
                    curClip.lengthSec = tok[1].getDoubleValue();
                else if (key == "FADEIN" && tok.size() >= 3)
                    curClip.fadeInSec = jmax (0.0, tok[2].getDoubleValue());
                else if (key == "FADEOUT" && tok.size() >= 3)
                    curClip.fadeOutSec = jmax (0.0, tok[2].getDoubleValue());
                else if (key == "LOOP" && tok.size() >= 2)
                    curClip.loop = tok[1].getIntValue() != 0;
                else if (inTake)
                {
                    if (key == "SOFFS" && tok.size() >= 2)
                        takeClip.offsetSec = tok[1].getDoubleValue();
                    else if (key == "PLAYRATE" && tok.size() >= 2)
                    {
                        takeClip.playRate = juce::jlimit (0.01, 100.0, tok[1].getDoubleValue());
                        curTakeHasPlayRate = true;
                    }
                    else if (key == "VOLPAN" && tok.size() >= 3)
                    {
                        takeClip.gain = tok[1].getDoubleValue();
                        takeClip.pan = jlimit (-1.0, 1.0, tok[2].getDoubleValue());
                    }
                    else if (key == "MUTE" && tok.size() >= 2)
                        takeClip.muted = tok[1].getIntValue() != 0;
                    else if (key == "NAME" && tok.size() >= 2)
                        takeClip.name = tok[1];
                    else if (key == "SEL" && tok.size() >= 2)
                        takeIsSelected = tok[1].getIntValue() != 0;
                }
                else
                {
                    if (key == "SOFFS" && tok.size() >= 2)
                        curClip.offsetSec = tok[1].getDoubleValue();
                    else if (key == "PLAYRATE" && tok.size() >= 2)
                        curClip.playRate = juce::jlimit (0.01, 100.0, tok[1].getDoubleValue());
                    else if (key == "VOLPAN" && tok.size() >= 3)
                    {
                        curClip.gain = tok[1].getDoubleValue();
                        curClip.pan = jlimit (-1.0, 1.0, tok[2].getDoubleValue());
                    }
                    else if (key == "MUTE" && tok.size() >= 2)
                        curClip.muted = tok[1].getIntValue() != 0;
                    else if (key == "NAME" && tok.size() >= 2)
                        curClip.name = tok[1];
                }
            }

            // ---- fonte de áudio ----
            if (! sourceTypes.empty() && block == "SOURCE")
            {
                const String type = sourceTypes.back();

                if (key == "FILE" && tok.size() >= 2)
                {
                    if (inTake)
                        takeClip.sourceFile = tok[1];
                    else
                        curClip.sourceFile = tok[1];
                }
                else if (key == "SAMPLES" && tok.size() >= 3 && type == "CLICK")
                {
                    d.clickUp = resolveMedia (tok[1]).getFullPathName();
                    d.clickDown = resolveMedia (tok[2]).getFullPathName();
                }
            }

            // ---- playlist SWS ----
            if (inPlaylist && block == "S&M_RGN_PLAYLIST")
            {
                const int raw = tok[0].getIntValue();

                if (raw != 0)
                {
                    const int regionId = raw & 0x3fffffff;   // remove bits altos do SWS
                    d.setlist.push_back (regionId);
                }
            }
        }

        if (inItem)
            finishClip();   // ITEM sem fechamento no EOF: preserva o clipe já parseado

        finishTrack();

        // Cor de fallback quando o Reaper não define PEAKCOL.
        {
            static const uint32 palette[] = {
                0xff4aa3d8, 0xffd85a30, 0xffd4537e, 0xff7f77dd,
                0xff1d9e75, 0xffba7517, 0xff378add, 0xffb04a4a };

            for (size_t i = 0; i < d.tracks.size(); ++i)
                if (d.tracks[i].colour == 0 || d.tracks[i].colour == 0xff000000)
                    d.tracks[i].colour = palette[i % (sizeof (palette) / sizeof (palette[0]))];
        }

        // Regiões: fechadas + abertas (sem fim definido).
        for (auto& r : closedRegions)
            d.regions.push_back (r);

        for (auto& kv : openRegions)
        {
            auto r = kv.second;
            r.endSec = d.lengthSeconds();
            d.regions.push_back (r);
        }

        // Usa o nome completo do marcador quando a região tem nome curto (SWS).
        for (auto& r : d.regions)
            for (auto& m : d.markers)
                if (! m.isRegion && m.name.isNotEmpty() && std::abs (m.timeSec - r.startSec) < 0.01)
                {
                    r.name = m.name;
                    break;
                }

        std::sort (d.regions.begin(), d.regions.end(),
                   [] (const Project::Region& a, const Project::Region& b) { return a.startSec < b.startSec; });

        // Mapa de tempo: garante o ponto inicial e ordena.
        if (d.tempoMap.empty())
            d.tempoMap.push_back ({ 0.0, d.bpm, d.numerator, d.denominator });

        std::sort (d.tempoMap.begin(), d.tempoMap.end(),
                   [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });

        if (d.tempoMap.front().timeSec > 0.0)
            d.tempoMap.insert (d.tempoMap.begin(), { 0.0, d.tempoMap.front().bpm,
                                                     d.tempoMap.front().numerator,
                                                     d.tempoMap.front().denominator });

        // Se não há playlist SWS, usa as regiões em ordem.
        if (d.setlist.empty())
            for (auto& r : d.regions)
                d.setlist.push_back (r.id);

        return d;
    }
}
