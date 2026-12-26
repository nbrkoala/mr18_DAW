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

    // extractChangelog: só as seções no intervalo (instalada, nova].
    {
        const auto md =
            "# Changelog\n\nintro descartado\n\n---\n\n"
            "## [0.9.5] — 2026-12-26\n### Recursos\n- coisa A\n\n---\n\n"
            "## [0.9.4] — 2026-12-26\n- coisa velha\n\n---\n\n"
            "## [0.9.6] — 2026-12-26\n### Ajustes\n- coisa B\n";

        const auto cl = U::extractChangelog (md, "0.9.4", "0.9.6");
        check (cl.contains ("0.9.5"), "inclui 0.9.5 (entre a instalada e a nova)");
        check (cl.contains ("0.9.6"), "inclui 0.9.6 (a nova)");
        check (cl.contains ("coisa A") && cl.contains ("coisa B"), "conteúdo das seções do intervalo");
        check (! cl.contains ("coisa velha"), "exclui o conteúdo da versão instalada");
        check (! cl.contains ("intro descartado"), "descarta o cabeçalho/intro do arquivo");

        // Salto de uma versão só: fica apenas a nova.
        const auto cl2 = U::extractChangelog (md, "0.9.5", "0.9.6");
        check (cl2.contains ("0.9.6") && ! cl2.contains ("0.9.5"), "salto 0.9.5->0.9.6 traz só a 0.9.6");
    }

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
