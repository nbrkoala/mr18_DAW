#pragma once

#include <juce_core/juce_core.h>

using namespace juce;

struct EqPresetBand
{
    int type = 2;      // 0=LowCut, 1=HighCut, 2=Peak, 3=LowShelf, 4=HighShelf
    double freq = 1000.0;
    double gain = 0.0;
    double q = 1.0;
};

struct EqPreset
{
    String name;
    String category;
    EqPresetBand bands[4];
};

namespace EqPresets
{
    // ============================================================================
    // 42 PRESETS DE EQ ORGANIZADOS POR CATEGORIA
    // ============================================================================
    static const EqPreset presets[] =
    {
        // -------------------------- ROCK / POP (10) --------------------------
        { "Kick Rock",           "Rock",
            { {2, 60,   6, 1.5}, {2, 300,  -4, 2}, {2, 4000, 4, 1}, {1, 30, 0, 0.7} } },
        { "Snare Rock",          "Rock",
            { {2, 200,  4, 1.5}, {2, 800,  -3, 2}, {2, 3000, 5, 1.5}, {2, 8000, 3, 1} } },
        { "Tom",                 "Rock",
            { {2, 120,  4, 1},   {2, 400,  -3, 2}, {2, 5000, 3, 1}, {1, 60, 0, 0.7} } },
        { "Overhead",            "Rock",
            { {1, 200,  0, 0.7}, {2, 500,  -2, 1}, {2, 8000, 4, 0.7}, {2, 12000, 3, 0.7} } },
        { "Guitarra Rhythm",     "Rock",
            { {1, 100,  0, 0.7}, {2, 400,  -3, 2}, {2, 2500, 4, 1.5}, {2, 5000, 3, 1} } },
        { "Guitarra Lead",       "Rock",
            { {1, 80,   0, 0.7}, {2, 800,  2, 1.5}, {2, 3000, 5, 1.5}, {2, 8000, 4, 1} } },
        { "Bass Rock",           "Rock",
            { {2, 60,   5, 1.5}, {2, 700,  4, 1.5}, {2, 2000, 2, 1}, {1, 40, 0, 0.7} } },
        { "Piano Rock",          "Rock",
            { {2, 100,  3, 1},   {2, 800,  -2, 1.5}, {2, 3000, 3, 1}, {2, 10000, 4, 0.7} } },
        { "Orgão/Hammond",       "Rock",
            { {2, 80,   3, 1},   {2, 500,  2, 1.5}, {2, 2500, 4, 1}, {2, 6000, 3, 0.7} } },
        { "Voz Rock Masculina",  "Rock",
            { {1, 100,  0, 0.7}, {2, 200,  2, 1.5}, {2, 3000, 5, 1.5}, {2, 10000, 3, 0.7} } },

        // -------------------------- VOCAL (8) --------------------------
        { "Voz Pop Feminina",    "Vocal",
            { {1, 120,  0, 0.7}, {2, 250,  2, 1.5}, {2, 4000, 4, 1.5}, {2, 12000, 4, 0.7} } },
        { "Voz MPB",             "Vocal",
            { {1, 100,  0, 0.7}, {2, 200,  3, 1.5}, {2, 3500, 4, 1.5}, {2, 10000, 3, 0.7} } },
        { "Voz Samba/Pagode",    "Vocal",
            { {1, 120,  0, 0.7}, {2, 300,  2, 2}, {2, 2500, 3, 1.5}, {2, 8000, 3, 0.7} } },
        { "Voz Gospel/Coral",    "Vocal",
            { {1, 80,   0, 0.7}, {2, 250,  2, 1}, {2, 3000, 3, 1}, {2, 8000, 2, 0.7} } },
        { "Voz Rap/Hip-Hop",     "Vocal",
            { {1, 100,  0, 0.7}, {2, 200,  3, 1.5}, {2, 2500, 4, 1.5}, {2, 6000, 2, 1} } },
        { "Voz Locutor/Podcast", "Vocal",
            { {1, 100,  0, 0.7}, {2, 200,  2, 1.5}, {2, 4000, 4, 1.5}, {4, 12000, 0, 1} } },
        { "Backing Vocal",       "Vocal",
            { {1, 150,  0, 0.7}, {2, 400,  -3, 2}, {2, 5000, 2, 1}, {2, 10000, 2, 0.7} } },
        { "Voz Latina/Salsa",    "Vocal",
            { {1, 100,  0, 0.7}, {2, 250,  2, 1.5}, {2, 3500, 4, 1.5}, {2, 10000, 3, 0.7} } },

        // -------------------------- SAMBA / PAGODE (8) --------------------------
        { "Surdo",               "Samba/Pagode",
            { {2, 60,   6, 1.5}, {2, 250,  -3, 2}, {2, 3000, 3, 1}, {1, 50, 0, 0.7} } },
        { "Caixa Samba",         "Samba/Pagode",
            { {2, 200,  4, 1.5}, {2, 800,  -2, 1.5}, {2, 4000, 5, 1.5}, {2, 10000, 3, 0.7} } },
        { "Repinique",           "Samba/Pagode",
            { {2, 300,  3, 1.5}, {2, 1500, 3, 1.5}, {2, 6000, 5, 1.5}, {2, 12000, 3, 0.7} } },
        { "Tamborim",            "Samba/Pagode",
            { {1, 400,  0, 0.7}, {2, 1500, 4, 1.5}, {2, 6000, 5, 1.5}, {2, 12000, 4, 0.7} } },
        { "Pandeiro",            "Samba/Pagode",
            { {1, 200,  0, 0.7}, {2, 400,  -2, 1.5}, {2, 8000, 5, 1.5}, {2, 15000, 3, 0.7} } },
        { "Cavaquinho",          "Samba/Pagode",
            { {1, 150,  0, 0.7}, {2, 500,  2, 1.5}, {2, 2500, 4, 1.5}, {2, 8000, 4, 0.7} } },
        { "Violão 7 Cordas",     "Samba/Pagode",
            { {2, 80,   3, 1},   {2, 250,  2, 1.5}, {2, 2000, 3, 1}, {2, 8000, 3, 0.7} } },
        { "Banjo/Bandolim",      "Samba/Pagode",
            { {1, 200,  0, 0.7}, {2, 800,  3, 1.5}, {2, 3000, 4, 1.5}, {2, 8000, 4, 0.7} } },

        // -------------------------- MÚSICA LATINA / MPB (8) --------------------------
        { "Contrabaixo Acústico", "Latina/MPB",
            { {2, 70,   4, 1.5}, {2, 300,  2, 1.5}, {2, 800,  3, 1}, {1, 50, 0, 0.7} } },
        { "Piano MPB/Bossa",     "Latina/MPB",
            { {2, 100,  2, 1},   {2, 600,  -2, 1.5}, {2, 3000, 3, 1}, {2, 10000, 4, 0.7} } },
        { "Violão Nylon/Clássico","Latina/MPB",
            { {2, 120,  2, 1},   {2, 300,  2, 1.5}, {2, 2500, 3, 1}, {2, 8000, 3, 0.7} } },
        { "Metais (Trompete/Sax)","Latina/MPB",
            { {1, 150,  0, 0.7}, {2, 500,  2, 1.5}, {2, 3000, 4, 1.5}, {2, 8000, 3, 0.7} } },
        { "Flauta/Flautim",      "Latina/MPB",
            { {1, 300,  0, 0.7}, {2, 1000, 2, 1.5}, {2, 4000, 3, 1.5}, {2, 10000, 4, 0.7} } },
        { "Congas/Bongô",        "Latina/MPB",
            { {2, 80,   4, 1.5}, {2, 250,  -2, 1.5}, {2, 4000, 4, 1.5}, {2, 10000, 3, 0.7} } },
        { "Timbales",            "Latina/MPB",
            { {2, 200,  3, 1.5}, {2, 1500, 4, 1.5}, {2, 5000, 4, 1.5}, {2, 12000, 3, 0.7} } },
        { "Acordeom/Sanfona",    "Latina/MPB",
            { {2, 100,  3, 1},   {2, 400,  2, 1.5}, {2, 2000, 3, 1}, {2, 5000, 3, 0.7} } },

        // -------------------------- TECLADOS / SINTETIZADORES (4) --------------------------
        { "Synth Bass",          "Teclados",
            { {2, 50,   6, 1.5}, {2, 200,  3, 1.5}, {2, 1500, 2, 1}, {1, 30, 0, 0.7} } },
        { "Pad/Strings",         "Teclados",
            { {1, 80,   0, 0.7}, {2, 300,  -2, 1}, {2, 3000, 2, 0.7}, {2, 10000, 3, 0.7} } },
        { "Rhodes/Wurlitzer",    "Teclados",
            { {2, 100,  3, 1},   {2, 800,  2, 1.5}, {2, 3000, 3, 1}, {2, 8000, 2, 0.7} } },
        { "Clavinet",            "Teclados",
            { {1, 150,  0, 0.7}, {2, 500,  3, 1.5}, {2, 2500, 4, 1.5}, {2, 8000, 3, 0.7} } },

        // -------------------------- UTILITÁRIOS (4) --------------------------
        { "Flat (Reset)",        "Utilitários",
            { {2, 100,  0, 2}, {2, 1000, 0, 2}, {2, 4000, 0, 2}, {2, 8000, 0, 2} } },
        { "High Pass Gentle",    "Utilitários",
            { {0, 60,   0, 0.7}, {2, 1000, 0, 2}, {2, 4000, 0, 2}, {2, 8000, 0, 2} } },
        { "High Pass Steep",     "Utilitários",
            { {0, 100,  0, 1.5}, {2, 1000, 0, 2}, {2, 4000, 0, 2}, {2, 8000, 0, 2} } },
        { "Low Pass",            "Utilitários",
            { {2, 100,  0, 2}, {2, 1000, 0, 2}, {2, 4000, 0, 2}, {4, 10000, 0, 1.5} } },
    };

    static constexpr int numPresets = sizeof (presets) / sizeof (presets[0]);

    // ============================================================================
    // HELPERS
    // ============================================================================
    inline const EqPreset* findByName (const String& name)
    {
        for (int i = 0; i < numPresets; ++i)
            if (presets[i].name == name)
                return &presets[i];
        return nullptr;
    }

    inline StringArray getAllNames()
    {
        StringArray names;
        for (int i = 0; i < numPresets; ++i)
            names.add (presets[i].name);
        return names;
    }

    inline StringArray getCategories()
    {
        StringArray cats;
        for (int i = 0; i < numPresets; ++i)
        {
            const String& cat = presets[i].category;
            if (! cats.contains (cat))
                cats.add (cat);
        }
        return cats;
    }

    inline StringArray getNamesForCategory (const String& category)
    {
        StringArray names;
        for (int i = 0; i < numPresets; ++i)
            if (presets[i].category == category)
                names.add (presets[i].name);
        return names;
    }
}