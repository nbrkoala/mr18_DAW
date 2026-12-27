// Testes da descoberta multi-console: parse do /xinfo, casa perfil, dedupe.
// Tudo lógica pura — nenhum soquete, nenhum message manager.
#include "ConsoleDiscovery.h"
#include "ConsoleProfile.h"

#include <juce_osc/juce_osc.h>
#include <algorithm>
#include <iostream>
#include <vector>

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static juce::OSCMessage makeXinfo (const char* ip, const char* name, const char* model)
{
    juce::OSCMessage m (juce::OSCAddressPattern ("/xinfo"));
    m.addString (ip);
    if (name  != nullptr) m.addString (name);
    if (model != nullptr) m.addString (model);
    return m;
}

int main()
{
    // ---- perfis: casa modelo -> console ---------------------------------
    check (profileForModel ("MR18") != nullptr && profileForModel ("MR18")->id == "xair", "MR18 -> xair");
    check (profileForModel ("XR18") != nullptr && profileForModel ("XR18")->id == "xair", "XR18 -> xair");
    check (profileForModel ("X18")  != nullptr && profileForModel ("X18")->id  == "xair", "X18 -> xair");
    check (profileForModel ("X-AIR") != nullptr && profileForModel ("X-AIR")->id == "xair", "X-AIR -> xair");
    check (profileForModel ("X32")  != nullptr && profileForModel ("X32")->id   == "x32",  "X32 -> x32");
    check (profileForModel ("M32")  != nullptr && profileForModel ("M32")->id   == "x32",  "M32 -> x32");
    check (profileForModel ("Ui24R") != nullptr && profileForModel ("Ui24R")->id == "soundcraft",
           "Soundcraft Ui24R -> perfil soundcraft experimental");
    check (profileForModel ("WING") != nullptr && profileForModel ("WING")->id == "wing", "WING -> wing");
    check (profileForModel ("Behringer WING") != nullptr && profileForModel ("Behringer WING")->id == "wing",
           "Behringer WING -> wing");
    check (profileForModel ("Soundcraft Ui24R") != nullptr && profileForModel ("Soundcraft Ui24R")->id == "soundcraft",
           "Soundcraft Ui24R (nome completo) -> soundcraft");
    check (profileForModel ("Signature 12") != nullptr && profileForModel ("Signature 12")->id == "soundcraft",
           "Soundcraft Signature -> soundcraft");
    check (profileForModel ("") == nullptr, "modelo vazio -> nullptr");
    check (profileForModel ("Coisas Aleatorias") == nullptr, "modelo irrelevante -> nullptr");

    // Sem falso positivo cruzado entre famílias.
    check (! profileForModel ("X32")->matchesModel ("MR18"), "X32 não casa MR18");
    check (! profileForModel ("MR18")->matchesModel ("X32"), "xair não casa X32");
    check (! profileForModel ("WING")->matchesModel ("X32"), "wing não casa X32");
    check (! profileForModel ("X32")->matchesModel ("WING"), "X32 não casa WING");
    check (! profileForModel ("Ui24R")->matchesModel ("MR18"), "soundcraft não casa MR18");
    check (! profileForModel ("MR18")->matchesModel ("Ui24R"), "xair não casa Soundcraft");

    // ---- dados do perfil + capacidades ----------------------------------
    {
        const auto* x = profileForId ("xair");
        check (x != nullptr && x->controlSupported, "xair controlável na Fase 1");
        check (x != nullptr && x->udpPort == 10024 && x->channelCount == 18 && x->busCount == 6,
               "xair: porta 10024, 18 canais, 6 buses");
        check (x != nullptr && x->usbRouteCount == 18 && x->supportsUsbRouting(), "xair: 18 rotas USB");
        check (x != nullptr && x->supportsPosTap(), "xair: pos/tap OSC suportado");
        check (x != nullptr && ! x->isExperimental() && ! x->isReadOnly() && x->canControl(),
               "xair: perfil estável (não experimental, não somente leitura)");

        const auto* z = profileForId ("x32");
        check (z != nullptr && ! z->controlSupported, "x32 ainda não controlável (Fase 2)");
        check (z != nullptr && z->udpPort == 10023 && z->channelCount == 32 && z->busCount == 16,
               "x32: porta 10023, 32 canais, 16 buses");
        check (z != nullptr && z->usbRouteCount == 32 && z->supportsUsbRouting(), "x32: 32 rotas USB");
        check (z != nullptr && ! z->supportsPosTap(), "x32: sem pos/tap no perfil (protocolo diferente)");
        check (z != nullptr && z->isExperimental() && z->isReadOnly() && ! z->canControl(),
               "x32: experimental e somente leitura");

        const auto* w = profileForId ("wing");
        check (w != nullptr && w->udpPort == 2222 && w->channelCount == 48 && w->busCount == 16,
               "wing: porta 2222, 48 canais, 16 buses");
        check (w != nullptr && w->usbRouteCount == 48 && w->supportsUsbRouting(), "wing: 48 rotas USB");
        check (w != nullptr && ! w->controlSupported && w->isExperimental() && w->isReadOnly()
                   && ! w->canControl() && ! w->supportsPosTap(),
               "wing: experimental, somente leitura, sem pos/tap");

        const auto* sc = profileForId ("soundcraft");
        check (sc != nullptr && sc->udpPort == 0 && sc->channelCount == 24 && sc->busCount == 10,
               "soundcraft: sem porta OSC mapeada, 24 canais, 10 buses");
        check (sc != nullptr && sc->usbRouteCount == 24 && sc->supportsUsbRouting(), "soundcraft: 24 rotas USB");
        check (sc != nullptr && ! sc->controlSupported && sc->isExperimental() && sc->isReadOnly()
                   && ! sc->canControl() && ! sc->supportsPosTap(),
               "soundcraft: experimental, somente leitura, sem pos/tap");

        // Resumo de capacidades: estável x experimental.
        check (x != nullptr && x->capabilitySummary().contains ("6 buses")
                   && x->capabilitySummary().contains ("18 rotas USB")
                   && x->capabilitySummary().contains ("pos/tap OSC")
                   && ! x->capabilitySummary().contains ("experimental"),
               "summary xair mostra capacidades e não é experimental");
        check (w != nullptr && w->capabilitySummary().contains ("experimental/somente leitura"),
               "summary wing marca experimental/somente leitura");
        check (sc != nullptr && sc->capabilitySummary().contains ("sem pos/tap"),
               "summary soundcraft avisa sem pos/tap");

        // Registry: 5 perfis, apenas xair estável/controlável.
        int stable = 0, experimental = 0;
        for (const auto& p : knownConsoleProfiles())
        {
            if (p.canControl()) ++stable;
            if (p.isExperimental() && p.isReadOnly()) ++experimental;
        }
        check (knownConsoleProfiles().size() == 4, "registry com 4 perfis");
        check (stable == 1 && experimental == 3, "1 perfil estável (xair) e 3 experimentais/somente leitura");
    }

    // ---- portas de descoberta (puras) -----------------------------------
    {
        const auto ports = ConsoleDiscovery::probePortsForProfiles (true);
        check (ports.size() == 3, "portas: xair, x32 e wing (soundcraft sem OSC fica de fora)");
        check (std::find (ports.begin(), ports.end(), 10024) != ports.end()
                   && std::find (ports.begin(), ports.end(), 10023) != ports.end()
                   && std::find (ports.begin(), ports.end(), 2222) != ports.end()
                   && std::find (ports.begin(), ports.end(), 0) == ports.end(),
               "portas conhecidas sem duplicata e sem porta 0");

        const auto stableOnly = ConsoleDiscovery::probePortsForProfiles (false);
        check (stableOnly.size() == 1 && stableOnly[0] == 10024,
               "modo estável sonda só a porta do X-Air");

        ConsoleDiscovery d;
        check (d.getProbePorts() == ports, "ConsoleDiscovery usa as portas dos perfis");
        ConsoleDiscovery stableDiscovery (0, false);
        check (stableDiscovery.getProbePorts().size() == 1, "construtor aceita includeExperimental=false");
    }

    // ---- parseFound: resposta /xinfo ------------------------------------
    {
        auto m = makeXinfo ("192.168.1.50", "Minha Mesa", "MR18");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.ip == "192.168.1.50" && f.name == "Minha Mesa" && f.model == "MR18", "parse ip/nome/modelo");
        check (f.profile != nullptr && f.profile->id == "xair", "parse casa perfil xair");
        check (f.port == 10024, "parse porta do perfil");
    }
    {
        // Consoles reais sempre enviam ip+nome+modelo; nome vazio é o caso mínimo.
        auto m = makeXinfo ("10.0.0.9", "", "X32");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.ip == "10.0.0.9" && f.name.isEmpty() && f.model == "X32" && f.port == 10023,
               "parse X32 com nome vazio");
        check (f.profile != nullptr && f.profile->id == "x32", "parse casa perfil x32");
    }
    {
        auto m = makeXinfo ("10.0.0.9", "Ui", "Ui24R");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.profile != nullptr && f.profile->id == "soundcraft" && f.port == 0 && f.ip == "10.0.0.9",
               "Ui24R: perfil soundcraft, porta OSC 0, ip preservado");
        check (! f.controlSupported() && f.isExperimental() && f.isReadOnly(), "Ui24R somente leitura");
        check (ConsoleDiscovery::capabilitySummary (f).contains ("experimental/somente leitura"),
               "summary do Found experimental");
    }
    {
        auto m = makeXinfo ("10.0.0.10", "Wing", "WING");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.profile != nullptr && f.profile->id == "wing" && f.port == 2222 && f.busCount() == 16
                   && f.usbRouteCount() == 48 && ! f.supportsPosTap() && ! f.controlSupported(),
               "WING: perfil experimental, porta 2222, capacidades lidas");
    }
    {
        auto m = makeXinfo ("10.0.0.11", "XR", "XR18");
        m.addString ("1.4.2");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.profile != nullptr && f.profile->id == "xair" && f.firmware == "1.4.2",
               "firmware opcional (4o argumento) lido sem afetar o perfil");
        check (f.controlSupported() && ! f.isExperimental() && ! f.isReadOnly(), "XR18 estável/controlável");
        check (f.busCount() == 6 && f.usbRouteCount() == 18 && f.supportsPosTap(), "XR18 capacidades estáveis");
    }
    {
        auto m = makeXinfo ("10.0.0.12", "Outro", "Coisas");
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.profile == nullptr && f.port == 0 && ! f.controlSupported() && ! f.isExperimental(),
               "console desconhecido continua sem perfil/porta");
        check (ConsoleDiscovery::capabilitySummary (f).contains ("desconhecido"),
               "summary de console desconhecido");
    }
    {
        juce::OSCMessage m (juce::OSCAddressPattern ("/other"));
        auto f = ConsoleDiscovery::parseFound (m);
        check (f.ip.isEmpty(), "mensagem sem ip -> Found vazio");
    }

    // ---- processMessage + dedupe ----------------------------------------
    {
        ConsoleDiscovery d;
        std::vector<ConsoleDiscovery::Found> list;
        int found = 0;

        d.onFound = [&] (const ConsoleDiscovery::Found& f)
        {
            ++found;
            ConsoleDiscovery::addUniqueFound (list, f);
        };

        d.processMessage (makeXinfo ("192.168.1.50", "A", "MR18"));
        d.processMessage (makeXinfo ("192.168.1.50", "A", "MR18"));   // duplicado
        d.processMessage (makeXinfo ("192.168.1.51", "B", "XR18"));
        d.processMessage (juce::OSCMessage (juce::OSCAddressPattern ("/nope")));   // ignorado

        check (found == 3, "onFound só para /xinfo válidas (3)");
        check (list.size() == 2, "dedupe por ip+porta (2 únicos)");
    }

    // ---- addUniqueFound direto ------------------------------------------
    {
        std::vector<ConsoleDiscovery::Found> list;
        ConsoleDiscovery::Found a; a.ip = "1.1.1.1"; a.port = 10024;
        ConsoleDiscovery::Found b; b.ip = "1.1.1.1"; b.port = 10024;   // mesmo ip+porta
        ConsoleDiscovery::Found c; c.ip = "1.1.1.1"; c.port = 10023;   // outra porta

        check (ConsoleDiscovery::addUniqueFound (list, a),  "adiciona primeiro");
        check (! ConsoleDiscovery::addUniqueFound (list, b), "rejeita duplicado ip+porta");
        check (ConsoleDiscovery::addUniqueFound (list, c),  "aceita mesma ip porta diferente");
        check (list.size() == 2, "lista com 2 únicos");
    }

    std::cout << (failures == 0 ? "ConsoleDiscoveryTests OK" : "ConsoleDiscoveryTests FALHOU")
              << " (" << failures << " falhas)" << std::endl;

    return failures == 0 ? 0 : 1;
}
