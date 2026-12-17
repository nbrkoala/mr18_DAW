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

    // Script do instalador: precisa ser LF. File::replaceWithText usa CRLF por
    // padrão no JUCE e o /bin/sh recusa um script CRLF (a atualização falhava
    // em silêncio, com o erro só no update.log).
    const auto scriptFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("mr18-apply-update-test.sh");
    scriptFile.deleteFile();
    check (U::writeApplyScript (scriptFile), "grava o script do instalador");

    const auto scriptText = scriptFile.loadFileAsString();
    check (! scriptText.containsChar ('\r'), "script do instalador sem CR (LF)");
    check (scriptText.contains ("#!/bin/sh"), "script do instalador com shebang");
    check (scriptText.contains ("ditto \"$NEW\" \"$APP\""), "script do instalador troca o bundle");

    juce::ChildProcess sh;

    if (sh.start (juce::StringArray { "/bin/sh", "-n", scriptFile.getFullPathName() }))
        check (sh.waitForProcessToFinish (5000) && sh.getExitCode() == 0, "script do instalador passa no sh -n");
    else
        check (false, "inicia o sh para validar o script");

    scriptFile.deleteFile();

    if (failures == 0)
        std::cout << "UpdateCheckerTests: OK" << std::endl;
    else
        std::cout << "UpdateCheckerTests: " << failures << " falha(s)" << std::endl;

    return failures == 0 ? 0 : 1;
}
