// Testes do updater: comparação de versões e leitura do manifesto.
// Não toca a rede nem a thread de download.

#include "UpdateChecker.h"

#include <iostream>

static int failures = 0;

static void check (bool ok, const char* what)
{
    if (! ok)
    {
        ++failures;
        std::cerr << "FALHOU: " << what << std::endl;
    }
}

int main()
{
    using U = UpdateChecker;

    check (U::compareVersions ("0.8.0", "0.8.0") == 0, "versões iguais");
    check (U::compareVersions ("0.10.0", "0.9.9") > 0, "0.10.0 > 0.9.9");
    check (U::compareVersions ("1.0", "1.0.1") < 0, "1.0 < 1.0.1");
    check (U::compareVersions ("0.8", "0.8.0") == 0, "segmento ausente vale 0");

    const auto r = U::parseManifest (R"({"version":"0.9.0","url":"https://exemplo/app.zip","sha256":"ABC123","size":42,"notes":"notas"})");
    check (r.isValid(), "manifesto válido");
    check (r.version == "0.9.0", "versão lida");
    check (r.sha256 == "abc123", "hash em minúsculas");
    check (r.size == 42, "tamanho lido");

    const auto broken = U::parseManifest ("{ isto não é json");
    check (! broken.isValid() && broken.error.isNotEmpty(), "manifesto inválido é recusado");

    const auto incomplete = U::parseManifest (R"({"version":"1.0"})");
    check (! incomplete.isValid(), "manifesto incompleto é recusado");

    if (failures == 0)
        std::cout << "UpdateCheckerTests: OK" << std::endl;
    else
        std::cout << "UpdateCheckerTests: " << failures << " falha(s)" << std::endl;

    return failures == 0 ? 0 : 1;
}
