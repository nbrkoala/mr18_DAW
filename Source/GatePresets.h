#pragma once

#include <juce_core/juce_core.h>

using namespace juce;

struct GatePreset
{
    String name;
    String category;
    double gateOn = 1;
    double gateThr = -40.0;
    double gateRange = 60.0;
    double gateAtk = 1.0;
    double gateHold = 50.0;
    double gateRel = 250.0;
};

namespace GatePresets
{
    static const GatePreset presets[] =
    {
        // GERAL (4)
        { "Gate Suave",            "Geral", 1, -30,  20,  5,  100, 500 },
        { "Gate Médio",            "Geral", 1, -40,  40,  2,   50, 300 },
        { "Gate Forte (Hard)",     "Geral", 1, -50,  60,  1,   20, 200 },
        { "Expander (Range 1:2)",  "Geral", 1, -35,  12,  5,  100, 400 },

        // DRUMS / PERCUSSÃO (10)
        { "Kick Gate",             "Drums", 1, -40,  60,  1,   50, 250 },
        { "Kick Tight",            "Drums", 1, -35,  40,  0.5, 30, 200 },
        { "Snare Gate",            "Drums", 1, -35,  50,  1,   50, 200 },
        { "Snare Tight",           "Drums", 1, -30,  40,  0.5, 20, 150 },
        { "Tom Gate",              "Drums", 1, -45,  60,  2,  100, 400 },
        { "Overhead Gate",         "Drums", 1, -40,  30,  5,  100, 300 },
        { "Room Mic Gate",         "Drums", 1, -50,  60,  10, 200, 500 },
        { "Hi-Hat Gate",           "Drums", 1, -35,  40,  1,   30, 200 },
        { "Ride Gate",             "Drums", 1, -40,  30,  2,   50, 300 },
        { "Percussão Gate",        "Drums", 1, -40,  50,  2,   50, 250 },

        // BASS (4)
        { "Bass Gate",             "Bass",  1, -40,  60,  5,  100, 300 },
        { "Bass Tight",            "Bass",  1, -35,  40,  2,   50, 250 },
        { "Synth Bass Gate",       "Bass",  1, -30,  50,  1,   50, 200 },
        { "Acoustic Bass Gate",    "Bass",  1, -45,  60,  10, 200, 500 },

        // GUITARRAS (4)
        { "Guitarra Rhythm Gate",  "Guitarra", 1, -40,  60,  2,   50, 250 },
        { "Guitarra Lead Gate",    "Guitarra", 1, -35,  40,  1,   50, 200 },
        { "Violão Gate",           "Guitarra", 1, -45,  60,  5,  100, 400 },
        { "Clean Guitar Gate",     "Guitarra", 1, -35,  30,  5,  100, 300 },

        // VOCAL (4)
        { "Voz Gate (Ruído)",      "Vocal", 1, -45,  60,  5,   50, 300 },
        { "Voz Expander",          "Vocal", 1, -40,  20,  10, 100, 500 },
        { "Podcast/Voice Gate",    "Vocal", 1, -50,  60,  5,  100, 400 },
        { "Backing Vocal Gate",    "Vocal", 1, -40,  40,  5,   50, 250 },

        // TECLADOS / SINTETIZADORES (4)
        { "Synth Gate",            "Teclados", 1, -35,  50,  1,   50, 250 },
        { "Pad Gate",              "Teclados", 1, -45,  40,  50, 200, 600 },
        { "Piano Gate",            "Teclados", 1, -40,  50,  5,  100, 300 },
        { "Organ Gate",            "Teclados", 1, -35,  40,  2,   50, 250 },

        // SAMBA / PAGODE / LATINA (6)
        { "Surdo Gate",            "Samba/Latina", 1, -40,  60,  2,  100, 400 },
        { "Caixa Samba Gate",      "Samba/Latina", 1, -35,  50,  1,   50, 200 },
        { "Repinique Gate",        "Samba/Latina", 1, -30,  40,  0.5, 30, 150 },
        { "Pandeiro Gate",         "Samba/Latina", 1, -35,  40,  1,   30, 200 },
        { "Tamborim Gate",         "Samba/Latina", 1, -30,  40,  0.5, 20, 150 },
        { "Congas/Bongô Gate",     "Samba/Latina", 1, -40,  50,  5,  100, 300 },

        // UTILITÁRIOS (4)
        { "Noise Gate Padrão",     "Utilitários", 1, -45,  60,  5,   50, 300 },
        { "Silêncio Total",        "Utilitários", 1, -60,  80,  1,   10, 100 },
        { "Microfone Aberto",      "Utilitários", 1, -30,  10,  10, 200, 500 },
        { "Ducking (Sidechain)",   "Utilitários", 1, -20,  60,  1,   10, 100 },
    };

    static constexpr int numPresets = sizeof (presets) / sizeof (presets[0]);

    inline const GatePreset* findByName (const String& name)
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