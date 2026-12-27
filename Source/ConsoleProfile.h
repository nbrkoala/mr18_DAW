#pragma once

#include <juce_core/juce_core.h>
#include <array>

// Perfil de cada console digital que o app sabe falar.
//
// A descoberta (ConsoleDiscovery) casa o modelo que chega no /xinfo com um
// perfil; o perfil diz a porta OSC, a contagem de canais/barramentos da mesa,
// as capacidades de roteamento e se o controle já está validado. O motor de
// áudio do app (18 canais) é independente da mesa: o perfil só descreve o
// console, nunca o playback.
//
// Estados de maturidade:
//  - xair (MR18/XR18/X18/UX): estável, controle OSC validado (padrão);
//  - x32/M32, wing e soundcraft: EXPERIMENTAIS e SOMENTE LEITURA por padrão.
//    `controlSupported` continua false e `experimental`/`readOnly` ficam true
//    até a validação de protocolo feita na bancada (nenhuma escrita OSC é
//    enviada para esses perfis).
struct ConsoleProfile
{
    juce::String id;                 // "xair", "x32", "wing", "soundcraft"
    juce::String label;              // texto exibido no menu
    int udpPort = 10024;             // 0 = porta OSC não mapeada (ex.: Ui via HTTP/WS)
    int channelCount = 18;
    int busCount = 6;
    bool controlSupported = false;   // Fase 1: só X-Air controla de fato
    int usbRouteCount = 0;           // saídas de rota USB (USB Sends) da mesa
    bool posTapSupported = false;    // tap de roteamento via OSC `.../pos` confirmado
    bool experimental = false;       // protocolo ainda não validado na bancada
    bool readOnly = false;           // sem escrita até a validação do protocolo

    bool supportsPosTap() const { return posTapSupported; }
    bool supportsUsbRouting() const { return usbRouteCount > 0; }
    bool isExperimental() const { return experimental; }
    bool isReadOnly() const { return readOnly; }

    // Só libera escrita/controle quando o protocolo está validado e o perfil
    // não é experimental nem somente-leitura.
    bool canControl() const { return controlSupported && ! experimental && ! readOnly; }

    // Texto curto de capacidades para menu/status (puro, testável).
    juce::String capabilitySummary() const
    {
        juce::String s;
        s << channelCount << " canais, " << busCount << " buses";

        if (usbRouteCount > 0)
            s << ", " << usbRouteCount << " rotas USB";

        s << (posTapSupported ? ", pos/tap OSC" : ", sem pos/tap");

        if (experimental || readOnly)
            s << " (experimental/somente leitura)";

        return s;
    }

    // Casa o modelo Reported pelo /xinfo da mesa (m[2]) com este perfil.
    // Cases: "MR18", "XR18", "X18", "UX16", "UX22", "X-AIR" (X-Air);
    //        "X32", "M32" (X32/M32); "WING" (WING);
    //        "Ui12/16/24(R)", "Soundcraft", "Signature", "Si ..." (Soundcraft).
    // Sem falso positivo cruzado entre as famílias ("X32" não contém nenhum
    // token X-Air e vice-versa; "WING" não casa X32/M32).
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

        if (id == "wing")
            return m.contains ("WING");

        if (id == "soundcraft")
            return m.contains ("SOUNDCRAFT") || m.contains ("UI12") || m.contains ("UI16")
                || m.contains ("UI24") || m.contains ("SIGNATURE")
                || m.contains ("SI IMPACT") || m.contains ("SI EXPRESSION")
                || m.contains ("SI PERFORMER") || m.contains ("PERFORMER");

        return false;
    }
};

// Registry estático: adicionar um console novo = adicionar uma linha aqui.
// Campos: id, label, porta, canais, buses, controlSupported, usbRoutes,
//         posTap, experimental, readOnly.
inline const std::array<ConsoleProfile, 4>& knownConsoleProfiles()
{
    static const std::array<ConsoleProfile, 4> profiles = []
    {
        std::array<ConsoleProfile, 4> p;
        p[0] = ConsoleProfile { "xair", "Behringer X-Air / MR18",          10024, 18,  6, true,  18, true,  false, false };
        p[1] = ConsoleProfile { "x32",  "Behringer X32 / Midas M32",       10023, 32, 16, false, 32, false, true,  true  };
        p[2] = ConsoleProfile { "wing", "Behringer WING",                   2222, 48, 16, false, 48, false, true,  true  };
        p[3] = ConsoleProfile { "soundcraft", "Soundcraft (Ui / Si / Signature)", 0, 24, 10, false, 24, false, true, true };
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
