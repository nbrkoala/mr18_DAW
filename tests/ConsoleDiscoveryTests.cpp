// Testes da descoberta multi-console: parse do /xinfo, casa perfil, dedupe.
// Tudo lógica pura — nenhum soquete, nenhum message manager.
#include "ConsoleDiscovery.h"
#include "ConsoleProfile.h"

#include <juce_osc/juce_osc.h>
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
    check (profileForModel ("Ui24R") == nullptr, "Soundcraft Ui desconhecido (Fase 3)");
    check (profileForModel ("") == nullptr, "modelo vazio -> nullptr");
    check (profileForModel ("Coisas Aleatorias") == nullptr, "modelo irrelevante -> nullptr");

    // Sem falso positivo cruzado entre famílias.
    check (! profileForModel ("X32")->matchesModel ("MR18"), "X32 não casa MR18");
    check (! profileForModel ("MR18")->matchesModel ("X32"), "xair não casa X32");

    // ---- dados do perfil -------------------------------------------------
    {
        const auto* x = profileForId ("xair");
        check (x != nullptr && x->controlSupported, "xair controlável na Fase 1");
        check (x != nullptr && x->udpPort == 10024 && x->channelCount == 18 && x->busCount == 6,
               "xair: porta 10024, 18 canais, 6 buses");

        const auto* z = profileForId ("x32");
        check (z != nullptr && ! z->controlSupported, "x32 ainda não controlável (Fase 2)");
        check (z != nullptr && z->udpPort == 10023 && z->channelCount == 32 && z->busCount == 16,
               "x32: porta 10023, 32 canais, 16 buses");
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
        check (f.profile == nullptr && f.port == 0 && f.ip == "10.0.0.9",
               "console desconhecido: sem perfil, porta 0, ip preservado");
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
