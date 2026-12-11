#pragma once

#include <juce_core/juce_core.h>

using namespace juce;

struct CompPreset
{
    String name;
    String category;
    double dynOn = 1;
    double dynThr = -20.0;
    double dynRatio = 4.0;
    double dynKnee = 2.0;
    double dynMgain = 6.0;
    double dynAtk = 10.0;
    double dynRel = 150.0;
    double dynMix = 100.0;
    double dynAuto = 0;
};

namespace CompPresets
{
    static const CompPreset presets[] =
    {
        // GERAL (6)
        { "Compressão Suave (Gentle)",        "Geral", 1, -15, 2,  2, 3,  30, 200, 100, 0 },
        { "Compressão Média",                 "Geral", 1, -20, 4,  2, 6,  15, 150, 100, 0 },
        { "Compressão Forte (Hard)",          "Geral", 1, -30, 8,  1, 12, 5,  100, 100, 0 },
        { "Limiting (Brickwall)",             "Geral", 1, -10, 11, 0, 0,  1,  50,  100, 0 },
        { "Parallel/NY Compression",          "Geral", 1, -25, 6,  3, 0,  10, 200, 50,  0 },
        { "Auto Time (Attack/Release Auto)",  "Geral", 1, -20, 4,  2, 6,  0,  0,   100, 1 },

        // DRUMS / PERCUSSÃO (8)
        { "Kick Punch",           "Drums", 1, -15, 4,  2, 4,  5,  100, 100, 0 },
        { "Kick Click/Attack",    "Drums", 1, -10, 3,  1, 2,  1,  50,  100, 0 },
        { "Snare Crack",          "Drums", 1, -20, 5,  1, 6,  3,  100, 100, 0 },
        { "Snare Fat/Body",       "Drums", 1, -15, 3,  2, 4,  10, 200, 100, 0 },
        { "Toms Control",         "Drums", 1, -18, 4,  2, 4,  10, 150, 100, 0 },
        { "Overhead Glue",        "Drums", 1, -12, 2,  3, 2,  30, 300, 100, 0 },
        { "Room Mic Smash",       "Drums", 1, -30, 10, 0, 15, 1,  50,  100, 0 },
        { "Percussão Geral",      "Drums", 1, -18, 4,  2, 4,  10, 150, 100, 0 },

        // BASS (6)
        { "Bass Fingers",         "Bass",  1, -15, 3,  2, 4,  20, 200, 100, 0 },
        { "Bass Pick",            "Bass",  1, -10, 4,  1, 3,  5,  100, 100, 0 },
        { "Bass Slap",            "Bass",  1, -20, 5,  1, 6,  2,  80,  100, 0 },
        { "Synth Bass",           "Bass",  1, -15, 4,  2, 5,  10, 150, 100, 0 },
        { "Acoustic Bass",        "Bass",  1, -12, 3,  3, 3,  30, 250, 100, 0 },
        { "Bass Consistency",     "Bass",  1, -18, 4,  2, 4,  15, 200, 100, 0 },

        // GUITARRAS (6)
        { "Guitarra Rhythm",      "Guitarra", 1, -18, 4,  2, 5,  15, 150, 100, 0 },
        { "Guitarra Lead/Solo",   "Guitarra", 1, -12, 3,  2, 4,  10, 200, 100, 0 },
        { "Guitarra Clean",       "Guitarra", 1, -15, 3,  3, 3,  20, 250, 100, 0 },
        { "Guitarra Distorcida",  "Guitarra", 1, -8,  6,  1, 6,  3,  80,  100, 0 },
        { "Violão Aço",           "Guitarra", 1, -20, 3,  3, 3,  25, 300, 100, 0 },
        { "Violão Nylon",         "Guitarra", 1, -18, 3,  3, 3,  30, 300, 100, 0 },

        // VOCAL (6)
        { "Voz Pop/Lead",         "Vocal", 1, -18, 4,  2, 5,  15, 150, 100, 0 },
        { "Voz Ballad/Suave",     "Vocal", 1, -12, 3,  3, 4,  25, 250, 100, 0 },
        { "Voz Rock/Agressiva",   "Vocal", 1, -25, 6,  1, 8,  5,  80,  100, 0 },
        { "Voz Rap/Fala",         "Vocal", 1, -20, 5,  2, 6,  10, 100, 100, 0 },
        { "Backing Vocal",        "Vocal", 1, -22, 4,  2, 4,  20, 200, 100, 0 },
        { "Voz Locutor/Podcast",  "Vocal", 1, -16, 3,  2, 4,  30, 300, 100, 0 },

        // TECLADOS / SINTETIZADORES (4)
        { "Synth Lead",           "Teclados", 1, -15, 4,  2, 5,  10, 150, 100, 0 },
        { "Pad/Strings",          "Teclados", 1, -12, 2,  3, 3,  50, 500, 100, 0 },
        { "Piano/Keys",           "Teclados", 1, -18, 3,  2, 4,  15, 200, 100, 0 },
        { "Organ/Hammond",        "Teclados", 1, -12, 3,  2, 4,  20, 250, 100, 0 },

        // SAMBA / PAGODE / LATINA (6)
        { "Surdo/Repinique",      "Samba/Latina", 1, -20, 5,  1, 6,  5,  80,  100, 0 },
        { "Caixa Samba",          "Samba/Latina", 1, -15, 4,  2, 5,  3,  100, 100, 0 },
        { "Pandeiro/Tamborim",    "Samba/Latina", 1, -10, 3,  2, 3,  2,  80,  100, 0 },
        { "Cavaquinho/Violão 7c", "Samba/Latina", 1, -18, 3,  3, 4,  15, 200, 100, 0 },
        { "Contrabaixo Acústico", "Samba/Latina", 1, -15, 4,  2, 5,  20, 250, 100, 0 },
        { "Metais/Sopros",        "Samba/Latina", 1, -15, 4,  2, 5,  10, 150, 100, 0 },

        // MASTER BUS / GLUE (4)
        { "Master Bus Glue",      "Master", 1, -5,  2,  3, 2,  30, 300, 100, 0 },
        { "Master Bus Punch",     "Master", 1, -10, 3,  2, 4,  15, 200, 100, 0 },
        { "Mix Bus Analog",       "Master", 1, -8,  2,  4, 2,  50, 400, 100, 0 },
        { "Master Limiter",       "Master", 1, -2,  11, 0, 0,  1,  50,  100, 0 },
    };

    static constexpr int numPresets = sizeof (presets) / sizeof (presets[0]);

    inline const CompPreset* findByName (const String& name)
    {
        for (int i = 0; i < numPresets; ++i)
            if (presets[i].name == name) return &presets[i];
        return nullptr;
    }

    inline StringArray getAllNames()
    {
        StringArray names;
        for (int i = 0; i < numPresets; ++i) names.add (presets[i].name);
        return names;
    }

    inline StringArray getCategories()
    {
        StringArray cats;
        for (int i = 0; i < numPresets; ++i)
        {
            const String& cat = presets[i].category;
            if (! cats.contains (cat)) cats.add (cat);
        }
        return cats;
    }

    inline StringArray getNamesForCategory (const String& category)
    {
        StringArray names;
        for (int i = 0; i < numPresets; ++i)
            if (presets[i].category == category) names.add (presets[i].name);
        return names;
    }
}