#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_cryptography/juce_cryptography.h>

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <unistd.h>
#endif

// Atualização pelo próprio app: verifica o manifesto publicado no GitHub
// Releases, baixa o ZIP, confere o SHA-256 do manifesto e instala com um script
// auxiliar (o app precisa fechar para trocar o próprio bundle).
//
// Manifesto (update.json), publicado junto de cada release:
// {
//   "version": "0.9.0",
//   "url": "https://github.com/<usuario>/<repo>/releases/download/v0.9.0/MR18-DAW-0.9.0.zip",
//   "sha256": "...",
//   "size": 123456789,
//   "notes": "..."
// }
//
// O URL abaixo é o canal estável do repositório nbrkoala/mr18_DAW: "latest"
// sempre aponta para o release mais novo publicado.
// Para testar sem rede pública: MR18_UPDATE_URL=http://localhost:8000/update.json
class UpdateChecker : public juce::Thread
{
public:
    struct Release
    {
        juce::String version, notes, zipUrl, sha256, error;
        juce::String changelog;   // seções do CHANGELOG.md entre a versão instalada e esta
        juce::int64 size = 0;

        bool isValid() const
        {
            return error.isEmpty() && version.isNotEmpty()
                && zipUrl.isNotEmpty() && sha256.isNotEmpty();
        }
    };

    static constexpr const char* defaultManifestUrl =
        "https://github.com/nbrkoala/mr18_DAW/releases/latest/download/update.json";

    // CHANGELOG.md no tag da versão nova (raw.githubusercontent). Usado para
    // mostrar o que muda entre a versão instalada e a que será instalada.
    static constexpr const char* changelogUrlTemplate =
        "https://raw.githubusercontent.com/nbrkoala/mr18_DAW/v%V/CHANGELOG.md";

    UpdateChecker() : juce::Thread ("UpdateChecker") {}
    ~UpdateChecker() override { stopThread (3000); }

    // Callbacks sempre na message thread.
    std::function<void (const Release&)> onCheckDone;   // Release inválido = sem novidade ou erro
    std::function<void (double)> onDownloadProgress;    // 0..1
    std::function<void (juce::File)> onDownloaded;      // ZIP conferido (SHA-256), pronto para instalar
    std::function<void (juce::String)> onError;

    void checkForUpdates()
    {
        if (isThreadRunning())
            return;

        release = {};
        mode = Mode::check;
        startThread();
    }

    void download (const Release& r)
    {
        if (isThreadRunning())
            return;

        release = r;
        mode = Mode::download;
        startThread();
    }

    // Cancelamento cooperativo: a thread para no próximo bloco lido/escrito.
    void cancel() { signalThreadShouldExit(); }

    // "0.10.0" > "0.9.9": comparação numérica por segmento, não de texto.
    static int compareVersions (juce::String a, juce::String b)
    {
        juce::StringArray pa, pb;
        pa.addTokens (a, ".", "");
        pb.addTokens (b, ".", "");

        for (int i = 0; i < juce::jmax (pa.size(), pb.size()); ++i)
        {
            const int x = i < pa.size() ? pa[i].getIntValue() : 0;
            const int y = i < pb.size() ? pb[i].getIntValue() : 0;

            if (x != y)
                return x < y ? -1 : 1;
        }

        return 0;
    }

    // Lê o update.json. Público e estático para poder ser testado.
    static Release parseManifest (const juce::String& json)
    {
        Release r;
        auto parsed = juce::JSON::parse (json);
        auto* o = parsed.getDynamicObject();

        if (o == nullptr)
        {
            r.error = "manifesto inválido";
            return r;
        }

        r.version = o->getProperty ("version").toString();
        r.notes   = o->getProperty ("notes").toString();
        r.zipUrl  = o->getProperty ("url").toString();
        r.sha256  = o->getProperty ("sha256").toString().toLowerCase();
        r.size    = (juce::int64) o->getProperty ("size");

        if (r.version.isEmpty() || r.zipUrl.isEmpty() || r.sha256.isEmpty())
            r.error = "manifesto incompleto";

        return r;
    }

    // Extrai do CHANGELOG.md as seções "## [X.Y.Z]" cujas versões estão no
    // intervalo (fromVersion, toVersion] — ou seja, o que muda do que está
    // instalado para a versão que será instalada. Seções fora do intervalo
    // (e o cabeçalho/intro do arquivo) são descartadas.
    static juce::String extractChangelog (const juce::String& markdown,
                                          const juce::String& fromVersion,
                                          const juce::String& toVersion)
    {
        juce::StringArray lines;
        lines.addLines (markdown);

        juce::StringArray sections;   // uma entrada por seção dentro do intervalo
        juce::String current;
        bool collecting = false;

        for (const auto& raw : lines)
        {
            const auto line = raw.trim();

            if (line.startsWith ("## ["))
            {
                if (collecting && ! current.trim().isEmpty())
                    sections.add (current.trim());

                // "## [0.9.4] — data" → versão entre colchetes. substring do JUCE
                // é (índice inicial, índice FINAL, exclusivo).
                const int open = line.indexOfChar ('[');
                const int close = line.indexOfChar (']');
                const auto ver = (open >= 0 && close > open) ? line.substring (open + 1, close)
                                                             : juce::String();

                // intervalo (fromVersion, toVersion]: ver > instalada E ver <= nova.
                collecting = ! ver.isEmpty()
                          && compareVersions (ver, fromVersion) > 0
                          && compareVersions (ver, toVersion) <= 0;

                current = collecting ? line : juce::String();
                continue;
            }

            if (collecting && ! line.isEmpty() && ! line.startsWith ("---"))
                current << line << "\n";
        }

        if (collecting && ! current.trim().isEmpty())
            sections.add (current.trim());

        juce::String out;

        for (int i = 0; i < sections.size(); ++i)
        {
            if (i > 0)
                out << "\n\n---\n\n";

            out << sections[i];
        }

        return out;
    }

    // Caminho do bundle .app em execução.
    static juce::File appBundle()
    {
        auto f = juce::File::getSpecialLocation (juce::File::currentExecutableFile);

        while (f.getParentDirectory() != f && ! f.hasFileExtension ("app"))
            f = f.getParentDirectory();

        return f;
    }

    // Script que troca o bundle depois que o app fecha (roda destacado).
    static juce::String buildApplyScript()
    {
        return juce::String::fromUTF8 (R"(
#!/bin/sh
# Troca o bundle depois que o app fecha. Args: APP NOVO_APP PID LOG
APP="$1"; NEW="$2"; PID="$3"; LOG="$4"
exec >>"$LOG" 2>&1
while kill -0 "$PID" 2>/dev/null; do sleep 0.3; done
BACKUP="$APP.old"
rm -rf "$BACKUP"
mv "$APP" "$BACKUP" || exit 1
if ditto "$NEW" "$APP"; then
    xattr -cr "$APP"
    open "$APP"
else
    rm -rf "$APP"
    mv "$BACKUP" "$APP"
    exit 1
fi
)");
    }

    // Sempre com LF: File::replaceWithText usa CRLF por padrão no JUCE, e um
    // script CRLF falha no /bin/sh ("syntax error: unexpected end of file") —
    // a atualização nunca era aplicada e o erro ficava só no update.log.
    static bool writeApplyScript (const juce::File& script)
    {
        return script.replaceWithText (buildApplyScript(), false, false, "\n");
    }

    // Instala o ZIP baixado: extrai, confere a assinatura, grava um script que
    // espera o app fechar e troca o bundle. Retorna true se o script iniciou;
    // o chamador deve fechar o app em seguida.
    bool install (const juce::File& zipFile, juce::String& error)
    {
        const auto app = appBundle();

        if (! app.hasFileExtension ("app") || ! app.isDirectory())
        {
            error = "não foi possível localizar o aplicativo";
            return false;
        }

        if (app.getFullPathName().startsWith ("/Volumes/"))
        {
            error = "o app está rodando do DMG; mova para Aplicativos antes de atualizar";
            return false;
        }

        const auto work = zipFile.getParentDirectory();
        const auto extracted = work.getChildFile ("extracted");
        extracted.deleteRecursively();
        extracted.createDirectory();

        // ditto preserva symlinks, permissões e xattrs (unzip comum não preserva).
        if (runTool ("ditto", { "-x", "-k", zipFile.getFullPathName(), extracted.getFullPathName() }, 180000) != 0)
        {
            error = "falha ao extrair o pacote";
            return false;
        }

        const auto newApp = extracted.getChildFile ("MR18 DAW.app");

        if (! newApp.isDirectory())
        {
            error = "pacote de atualização inválido";
            return false;
        }

        if (runTool ("codesign", { "--verify", "--deep", "--strict", newApp.getFullPathName() }, 30000) != 0)
        {
            error = "assinatura do app baixado é inválida";
            return false;
        }

        const auto script = work.getChildFile ("apply-update.sh");

        if (! writeApplyScript (script))
        {
            error = "não foi possível gravar o instalador";
            return false;
        }

        script.setExecutePermission (true);

        const auto log = work.getChildFile ("update.log");
        const auto pid = juce::String (currentProcessId());
        const auto cmd = "/bin/sh " + shellQuote (script.getFullPathName()) + " "
                       + shellQuote (app.getFullPathName()) + " "
                       + shellQuote (newApp.getFullPathName()) + " "
                       + pid + " "
                       + shellQuote (log.getFullPathName());

        if (! app.getParentDirectory().hasWriteAccess())
        {
            // /Aplicativos sem permissão de escrita: pede a senha do administrador.
            juce::ChildProcess p;

            if (! p.start (juce::StringArray { "osascript", "-e", "do shell script " + appleScriptString (cmd)
                                                  + " with administrator privileges" }))
            {
                error = "não foi possível pedir permissão de administrador";
                return false;
            }

            return true;
        }

        // Destacado do app: continua rodando depois que este processo fechar.
        juce::ChildProcess p;

        if (! p.start (juce::StringArray { "/bin/sh", "-c", cmd + " >/dev/null 2>&1 &" }))
        {
            error = "não foi possível iniciar o instalador";
            return false;
        }

        return true;
    }

private:
    enum class Mode { check, download };

    static juce::File updatesDir()
    {
        auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                    .getChildFile ("MR18Daw").getChildFile ("Updates");
        d.createDirectory();
        return d;
    }

    void run() override { mode == Mode::check ? runCheck() : runDownload(); }

    void runCheck()
    {
        const auto url = juce::SystemStats::getEnvironmentVariable ("MR18_UPDATE_URL", defaultManifestUrl);
        Release r;

        if (threadShouldExit())
            return;

        const auto json = juce::URL (url).readEntireTextStream (false);

        if (threadShouldExit())
            return;

        if (json.isEmpty())
            r.error = "sem resposta do servidor";
        else
            r = parseManifest (json);

        // Há versão nova? Busca o CHANGELOG.md do tag para mostrar o que muda
        // entre a versão instalada (MR18_VERSION) e a que será instalada.
        if (r.isValid() && compareVersions (r.version, MR18_VERSION) > 0)
        {
            auto clUrl = juce::String (changelogUrlTemplate);
            clUrl = clUrl.replace ("%V", r.version);
            const auto md = juce::URL (clUrl).readEntireTextStream (false);

            if (threadShouldExit())
                return;

            if (! md.isEmpty())
                r.changelog = extractChangelog (md, MR18_VERSION, r.version);
        }

        postCheck (r);
    }

    void runDownload()
    {
        const auto dir = updatesDir().getChildFile (release.version);
        dir.createDirectory();
        const auto zip = dir.getChildFile ("update.zip");

        // Duas tentativas: downloads grandes podem ser cortados pela rede.
        DownloadResult result;

        for (int attempt = 0; attempt < 2; ++attempt)
        {
            result = downloadOnce (zip, release.size);

            if (result.error.isEmpty() || ! result.retryable || threadShouldExit())
                break;

            postProgress (0.0);   // reinicia a barra na nova tentativa
        }

        if (threadShouldExit())
            return;

        if (result.error.isNotEmpty())
        {
            postError (result.error);
            return;
        }

        auto cb = onDownloaded;

        juce::MessageManager::callAsync ([cb, zip]
        {
            if (cb) cb (zip);
        });
    }

    struct DownloadResult
    {
        juce::String error;      // vazio = arquivo íntegro
        bool retryable = false;  // erro de rede: vale tentar de novo
    };

    // Um download completo; só retorna sem erro se o arquivo chegou inteiro
    // (tamanho esperado) e com o SHA-256 do manifesto.
    DownloadResult downloadOnce (const juce::File& zip, juce::int64 expectedSize)
    {
        zip.deleteFile();

        juce::WebInputStream in (juce::URL (release.zipUrl), false);
        in.withConnectionTimeout (15000);   // não trava para sempre se a rede cair

        if (! in.connect (nullptr))
            return { "não foi possível conectar ao servidor de atualização", true };

        if (in.getStatusCode() >= 400)
            return { "servidor de atualização respondeu " + juce::String (in.getStatusCode()), false };

        juce::FileOutputStream out (zip);

        if (! out.openedOk())
            return { "não foi possível gravar o download", false };

        const auto total = in.getTotalLength() > 0 ? in.getTotalLength() : expectedSize;
        juce::int64 done = 0;
        int lastPercent = -1;
        char buffer[64 * 1024];

        while (! threadShouldExit())
        {
            const int n = in.read (buffer, sizeof (buffer));

            if (n <= 0)
                break;

            if (! out.write (buffer, (size_t) n))
                return { "falha ao gravar o download", false };

            done += n;

            if (total > 0)
            {
                const int percent = (int) (done * 100 / total);

                if (percent != lastPercent)
                {
                    lastPercent = percent;
                    postProgress ((double) done / (double) total);
                }
            }
        }

        out.flush();

        if (threadShouldExit())
            return {};

        // read() devolve 0 no fim do arquivo E quando a conexão cai: sem esta
        // conferência de tamanho, um download cortado só aparecia como SHA-256
        // divergente. (Antes: done != zip.getSize(), sempre falso.)
        if (in.isError() || (total > 0 && done != total))
        {
            zip.deleteFile();
            return { "download incompleto (" + juce::String (done) + " de " + juce::String (total) + " bytes)", true };
        }

        if (juce::SHA256 (zip).toHexString().toLowerCase() != release.sha256)
        {
            zip.deleteFile();
            return { "o arquivo baixado não confere (SHA-256)", false };
        }

        return {};
    }

    void postCheck (const Release& r)
    {
        auto cb = onCheckDone;

        juce::MessageManager::callAsync ([cb, r]
        {
            if (cb) cb (r);
        });
    }

    void postProgress (double p)
    {
        auto cb = onDownloadProgress;

        juce::MessageManager::callAsync ([cb, p]
        {
            if (cb) cb (p);
        });
    }

    void postError (const juce::String& message)
    {
        auto cb = onError;

        juce::MessageManager::callAsync ([cb, message]
        {
            if (cb) cb (message);
        });
    }

    // Aspas simples do shell (caminhos com espaço/aspas).
    static juce::String shellQuote (const juce::String& s)
    {
        return "'" + s.replace ("'", "'\\''") + "'";
    }

    static int currentProcessId()
    {
       #if JUCE_WINDOWS
        return (int) GetCurrentProcessId();
       #else
        return (int) getpid();
       #endif
    }

    // Literal de string do AppleScript.
    static juce::String appleScriptString (const juce::String& s)
    {
        return "\"" + s.replace ("\\", "\\\\").replace ("\"", "\\\"") + "\"";
    }

    static int runTool (const juce::String& program, const juce::StringArray& args, int timeoutMs)
    {
        juce::StringArray cmd { program };
        cmd.addArray (args);

        juce::ChildProcess p;

        if (! p.start (cmd))
            return -1;

        if (! p.waitForProcessToFinish (timeoutMs))
        {
            p.kill();
            return -1;
        }

        return (int) p.getExitCode();
    }

    Mode mode = Mode::check;
    Release release;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateChecker)
};
