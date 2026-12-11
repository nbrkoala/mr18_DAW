#pragma once

#include "ReaperImport.h"
#include "Project.h"

// Conversão de um projeto REAPER (.rpp) para .mr18, opcionalmente copiando
// as mídias para uma subpasta "Audio" ao lado do projeto convertido.
struct RppConversionSummary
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

namespace RppConverter
{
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

    inline RppConversionSummary convert (const juce::File& rppFile, const juce::File& destFile, bool copyAudio)
    {
        RppConversionSummary summary;

        if (! rppFile.existsAsFile())
        {
            summary.error = juce::String::fromUTF8 ("Arquivo .rpp não encontrado.");
            return summary;
        }

        const juce::File realRpp = ReaperImport::resolveProjectFile (rppFile);
        Project::Data d = ReaperImport::parse (realRpp);

        if (d.tracks.empty() && d.clips.empty())
        {
            summary.error = juce::String::fromUTF8 ("Nada foi importado do .rpp.");
            return summary;
        }

        juce::File dest = destFile;

        if (! dest.hasFileExtension ("mr18"))
            dest = dest.withFileExtension ("mr18");

        juce::File destDir = dest.getParentDirectory();
        destDir.createDirectory();

        if (copyAudio)
        {
            const juce::File audioDir = destDir.getChildFile ("Audio");

            if (! audioDir.isDirectory())
                audioDir.createDirectory();

            summary.audioFolder = audioDir.getFullPathName();

            for (auto& c : d.clips)
            {
                if (c.isClick || c.isMidi)
                    continue;

                juce::File src;

                if (c.file.isNotEmpty())
                    src = d.resolveMedia (c.file);

                if (! src.existsAsFile() && c.sourceFile.isNotEmpty())
                    src = d.resolveMedia (c.sourceFile);

                if (! src.existsAsFile())
                {
                    c.missing = true;
                    continue;
                }

                const juce::File target = uniqueChild (audioDir, src.getFileName());

                if (src.copyFileTo (target))
                {
                    c.file = target.getFullPathName();
                    c.sourceFile = target.getFullPathName();
                    c.missing = false;
                    ++summary.copiedAudio;
                }
                else
                {
                    c.missing = true;
                }
            }

            // Sons de clique referenciados pelo projeto.
            auto copyClick = [&] (juce::String& path)
            {
                if (path.isEmpty()) return;

                const juce::File src = d.resolveMedia (path);
                if (! src.existsAsFile()) return;

                const juce::File target = uniqueChild (audioDir, src.getFileName());

                if (src.copyFileTo (target))
                    path = target.getFullPathName();
            };

            copyClick (d.clickUp);
            copyClick (d.clickDown);
        }

        d.projectDir = destDir.getFullPathName();

        // Remove duplicate regions (same startSec and endSec within 0.01s tolerance)
        std::sort (d.regions.begin(), d.regions.end(),
                   [] (const Project::Region& a, const Project::Region& b)
                   {
                       if (std::abs (a.startSec - b.startSec) > 0.01)
                           return a.startSec < b.startSec;
                       if (std::abs (a.endSec - b.endSec) > 0.01)
                           return a.endSec < b.endSec;
                       return a.id < b.id;
                   });

        d.regions.erase (std::unique (d.regions.begin(), d.regions.end(),
                                      [] (const Project::Region& a, const Project::Region& b)
                                      {
                                          return std::abs (a.startSec - b.startSec) < 0.01 &&
                                                 std::abs (a.endSec - b.endSec) < 0.01;
                                      }), d.regions.end());

        if (! Project::save (d, dest))
        {
            summary.error = juce::String::fromUTF8 ("Não foi possível salvar o .mr18.");
            return summary;
        }

        summary.ok = true;
        summary.tracks = (int) d.tracks.size();
        summary.clips = (int) d.clips.size();
        summary.regions = (int) d.regions.size();
        summary.markers = (int) d.markers.size();
        summary.missingMedia = d.missingMediaCount();
        summary.destPath = dest.getFullPathName();
        return summary;
    }
}
