#pragma once

#include <juce_core/juce_core.h>
#include <array>

// Perfil de cada console digital que o app sabe falar.
//
// A descoberta (ConsoleDiscovery) casa o modelo que chega no /xinfo com um
// perfil; o perfil diz a porta OSC, a contagem de canais/barramentos da mesa
// e se o controle já está implementado. O motor de áudio do app (18 canais)
// é independente da mesa: o perfil só descreve o console, nunca o playback.
struct ConsoleProfile
{
    juce::String id;                 // "xair", "x32", ...
    juce::String label;              // texto exibido no menu
    int udpPort = 10024;
    int channelCount = 18;
    int busCount = 6;
    bool controlSupported = false;   // Fase 1: só X-Air controla de fato

    // Casa o modelo Reported pelo /xinfo da mesa (m[2]) com este perfil.
    // Cases: "MR18", "XR18", "X18", "UX16", "UX22", "X-AIR" (X-Air);
    //        "X32", "M32" (X32/M32). Sem falso positivo cruzado entre as
    // famílias ("X32" não contém nenhum token X-Air e vice-versa).
    bool matchesModel (const juce::String& model) const
    {
        const auto m = model.toUpperCase().trim();

        if (m.isEmpty())
            return false;

        if (id == "xair")
            return m.contains ("MR18") || m.contains ("XR18") || m.contains ("X18")
                || m.contains ("UX16") || m.contains ("UX22")
                || m.contains ("X-AIR") || m.contains ("XAIR");

        if (id == "x32")
            return m.contains ("X32") || m.contains ("M32");

        return false;
    }
};

// Registry estático: adicionar um console novo = adicionar uma linha aqui.
inline const std::array<ConsoleProfile, 2>& knownConsoleProfiles()
{
    static const std::array<ConsoleProfile, 2> profiles = []
    {
        std::array<ConsoleProfile, 2> p;
        p[0] = ConsoleProfile { "xair", "Behringer X-Air / MR18",   10024, 18,  6, true  };
        p[1] = ConsoleProfile { "x32",  "Behringer X32 / Midas M32", 10023, 32, 16, false };
        return p;
    }();

    return profiles;
}

inline const ConsoleProfile* profileForModel (const juce::String& model)
{
    for (const auto& p : knownConsoleProfiles())
        if (p.matchesModel (model))
            return &p;

    return nullptr;
}

inline const ConsoleProfile* profileForId (const juce::String& id)
{
    for (const auto& p : knownConsoleProfiles())
        if (p.id == id)
            return &p;

    return nullptr;
}
