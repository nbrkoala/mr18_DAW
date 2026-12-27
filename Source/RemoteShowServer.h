#pragma once

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

// Acesso remoto ao Modo Show no celular via browser: http://<ip>/show
// HTTP/1.1 mínimo sobre juce::StreamingSocket (JUCE 7.0.12 sem juce_webserver).
class RemoteShowServer : public juce::Thread
{
public:
    struct Callbacks
    {
        std::function<juce::var (const juce::String& instanceId)> getState;
        std::function<void (int)> playRegion;
        std::function<void (int)> recordRegion;
        std::function<void (bool)> startSequence;   // false=tocar todas, true=gravar todas
        std::function<void()> stop;
        std::function<void()> panic;                // PÂNICO: para tudo + bypass geral (som seguro)
        std::function<void (int, int)> moveRegion;                 // from,to
        std::function<void (const std::vector<int>&)> setOrder;    // order

        // Personal monitoring. `instanceId` isola escolha/faders por cliente remoto.
        // source/channel `channel`, target `bus`, per-channel send `value`.
        std::function<bool (const juce::String& instanceId, int, int, float)> setChannelMonitorSend;
        // overall `bus` volume `value`.
        std::function<bool (const juce::String& instanceId, int, float)> setMonitorBusVolume;
        // selected `bus`.
        std::function<bool (const juce::String& instanceId, int)> setMonitorBus;
        // Fechar aba / remover instância libera slot.
        std::function<void (const juce::String& instanceId)> leaveInstance;
        // Permissão por projeto + Bus: Organizar / pausa / ação fim só para quem tem Modo Show.
        std::function<bool (const juce::String& instanceId)> canAccessShow;
        std::function<void (int regionIndex, int pauseAfterSec)> setRegionPause;
        std::function<void (int regionEndAction)> setRegionEndAction;
        // Volumes rápidos de palco (0=Click 1=Guia 2=VS) e cronômetro do show.
        std::function<void (int role, double volumeDb)> setQuickVolume;
        std::function<void()> resetShowClock;
        // Layout por instância; BOTH/SHOW_ONLY só para Buses liberados.
        std::function<bool (const juce::String& instanceId, const juce::String& mode)> setScreenMode;
    };

    explicit RemoteShowServer (Callbacks cb) : juce::Thread ("MR18 Remote Show"), callbacks (std::move (cb)) {}

    ~RemoteShowServer() override { stop(); }

    bool start (int portToUse = 8080, const juce::String& bindAddress = {})
    {
        stop();

        port = portToUse;
        sessionToken = juce::Uuid().toString().removeCharacters ("-");
        listener = std::make_unique<juce::StreamingSocket>();

        if (! listener->createListener (port, bindAddress))
        {
            lastError = juce::String::fromUTF8 ("Não foi possível abrir porta ") + juce::String (port);
            listener.reset();
            sessionToken.clear();
            return false;
        }

        if (port == 0)
            port = listener->getBoundPort();   // porta efêmera (testes)

        stateVersion.store (1, std::memory_order_release);
        running = true;
        lastError.clear();
        startThread();
        return true;
    }

    void stop()
    {
        running = false;
        signalThreadShouldExit();

        if (listener != nullptr)
            listener->close();

        // Fecha o cliente em curso: destrava um read() parado (senão o
        // stopThread estoura os 2 s e a thread é morta à força no meio do handle).
        if (auto* c = currentClient.load())
            c->close();

        stopThread (2000);
        listener.reset();
        sessionToken.clear();
    }

    bool isRunning() const { return running.load(); }
    int getPort() const { return port; }
    juce::String getLastError() const { return lastError; }
    juce::String getSessionToken() const { return sessionToken; }
    juce::uint64 getStateVersion() const { return stateVersion.load (std::memory_order_acquire); }

    juce::StringArray getNetworkUrls() const
    {
        juce::StringArray urls;
        // Porta 80 padrão HTTP pode ser omitida: http://<ip>/show. Fallback usa :8080.
        const juce::String suffix = (port == 80 ? juce::String ("/show") : ":" + juce::String (port) + "/show");

        // localhost
        urls.add ("http://127.0.0.1" + suffix);

        // IPv4 LAN
        juce::Array<juce::IPAddress> addresses = juce::IPAddress::getAllAddresses (false);

        for (const auto& a : addresses)
        {
            const juce::String s = a.toString();
            if (s.isEmpty() || s.startsWith ("127.") || s == "0.0.0.0")
                continue;

            const juce::String url = "http://" + s + suffix;
            urls.addIfNotAlreadyThere (url);
        }

        return urls;
    }

    // Conexão simplificada: uma única URL LAN pronta; QR usa exatamente ela.
    juce::String getPreferredNetworkUrl() const
    {
        const auto urls = getNetworkUrls();

        for (const auto& u : urls)
            if (! u.contains ("127.0.0.1"))
                return u;

        return urls.isEmpty() ? juce::String() : urls[0];
    }

    void run() override
    {
        while (! threadShouldExit() && running.load())
        {
            if (listener == nullptr)
                break;

            std::unique_ptr<juce::StreamingSocket> client (listener->waitForNextConnection());

            if (client == nullptr)
            {
                if (running.load() && ! threadShouldExit())
                    juce::Thread::sleep (10);
                continue;
            }

            currentClient = client.get();
            handleClient (*client);
            currentClient = nullptr;
            client->close();
        }
    }

private:
    struct Request
    {
        juce::String method;
        juce::String path;
        juce::String query;
        juce::String body;
        juce::StringArray headers;
    };

    Callbacks callbacks;
    std::unique_ptr<juce::StreamingSocket> listener;
    std::atomic<bool> running { false };
    std::atomic<juce::StreamingSocket*> currentClient { nullptr };   // p/ stop() destravar o read em curso
    int port = 8080;
    juce::String lastError;
    juce::String sessionToken;   // invalidado no stop; página antiga exige reload

    // Controle de concorrência otimista das escritas de configuração:
    // cada escrita aceita incrementa stateVersion; um POST que traga
    // expectedVersion/baseVersion (ou If-Match) diferente do atual recebe
    // 409 Conflict e NÃO executa o callback (a página recarrega o estado).
    std::atomic<juce::uint64> stateVersion { 1 };
    juce::CriticalSection writeLock;   // serializa checagem + escrita
    int lastResponseStatus = 0;        // só thread do servidor (para o bump pós-sucesso)

    void handleClient (juce::StreamingSocket& client)
    {
        Request req;

        if (! readRequest (client, req))
        {
            writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"bad request\"}");
            return;
        }

        handleRequest (client, req);
    }

    bool readRequest (juce::StreamingSocket& client, Request& req)
    {
        juce::String raw;
        char buf[4096];
        const int maxHeader = 64 * 1024;
        const int maxBody = 4 * 1024 * 1024;

        // headers (com teto de tempo e saída no stop: cliente idle/conexão
        // especulativa do browser não pode travar o servidor para sempre)
        const juce::int64 deadlineMs = juce::Time::getCurrentTime().toMilliseconds() + 5000;

        while (raw.length() < maxHeader)
        {
            if (threadShouldExit() || juce::Time::getCurrentTime().toMilliseconds() > deadlineMs)
                return false;

            const int n = client.read (buf, (int) sizeof (buf) - 1, false);

            if (n < 0)
            {
                if (threadShouldExit())
                    return false;

                client.waitUntilReady (true, 100);
                continue;
            }

            if (n == 0) { client.waitUntilReady (true, 100); continue; }

            buf[n] = 0;
            raw += juce::String::fromUTF8 (buf, n);

            if (raw.contains ("\r\n\r\n") || raw.contains ("\n\n"))
                break;
        }

        int headerEnd = raw.indexOf ("\r\n\r\n");
        int headerLen = 4;

        if (headerEnd < 0)
        {
            headerEnd = raw.indexOf ("\n\n");
            headerLen = 2;
        }

        if (headerEnd < 0)
            return false;

        juce::String headerPart = raw.substring (0, headerEnd);
        juce::String bodyPart = raw.substring (headerEnd + headerLen);

        req.headers = juce::StringArray::fromLines (headerPart);
        parseRequestLine (req, headerPart);

        int contentLength = headerInt (headerPart, "Content-Length", 0);
        if (contentLength < 0 || contentLength > maxBody)
            return false;

        // body (mesmas proteções do cabeçalho)
        while (bodyPart.getNumBytesAsUTF8() < (size_t) contentLength)
        {
            if (threadShouldExit() || juce::Time::getCurrentTime().toMilliseconds() > deadlineMs)
                return false;

            const int n = client.read (buf, (int) sizeof (buf) - 1, false);

            if (n < 0)
            {
                if (threadShouldExit())
                    return false;

                client.waitUntilReady (true, 100);
                continue;
            }

            if (n == 0) { client.waitUntilReady (true, 100); continue; }

            buf[n] = 0;
            bodyPart += juce::String::fromUTF8 (buf, n);
        }

        req.body = bodyPart.substring (0, contentLength);
        return req.method.isNotEmpty() && req.path.isNotEmpty();
    }

    static void parseRequestLine (Request& req, const juce::String& headerPart)
    {
        const auto lines = juce::StringArray::fromLines (headerPart);
        if (lines.isEmpty()) return;

        const juce::String first = lines[0].trim();
        const int p1 = first.indexOfChar (' ');
        const int p2 = p1 >= 0 ? first.indexOfChar (p1 + 1, ' ') : -1;

        if (p1 < 0) return;

        req.method = first.substring (0, p1).toUpperCase();
        juce::String target = p2 >= 0 ? first.substring (p1 + 1, p2) : first.substring (p1 + 1);

        const int q = target.indexOfChar ('?');
        if (q >= 0)
        {
            req.query = target.substring (q + 1);
            target = target.substring (0, q);
        }
        else req.query.clear();

        req.path = urlDecode (target);
    }

    static juce::String headerValue (const juce::String& headers, const juce::String& name)
    {
        const auto lines = juce::StringArray::fromLines (headers);
        const juce::String prefix = name + ":";

        for (auto line : lines)
        {
            line = line.trim();
            if (line.startsWithIgnoreCase (prefix))
                return line.substring (prefix.length()).trim();
        }

        return {};
    }

    static int headerInt (const juce::String& headers, const juce::String& name, int def)
    {
        const juce::String v = headerValue (headers, name);
        return v.isEmpty() ? def : v.getIntValue();
    }

    static juce::String urlDecode (juce::String s)
    {
        return juce::URL::removeEscapeChars (s.replaceCharacter ('+', ' '));
    }

    static juce::String queryParam (const Request& req, const juce::String& key)
    {
        // query + form body + JSON simples
        const juce::String combined = req.query + "&" + req.body;

        if (req.body.trimStart().startsWithChar ('{'))
        {
            auto v = juce::JSON::parse (req.body);
            if (v.isObject())
            {
                auto* obj = v.getDynamicObject();
                if (obj != nullptr && obj->hasProperty (key))
                    return juce::JSON::toString (obj->getProperty (key));   // arrays order etc.
            }
        }

        const auto pairs = juce::StringArray::fromTokens (combined, "&", "");
        const juce::String prefix = key + "=";

        for (auto p : pairs)
        {
            p = p.trim();
            if (p.startsWith (prefix))
                return urlDecode (p.substring (prefix.length()));
            if (p.startsWithIgnoreCase (prefix))
                return urlDecode (p.substring (prefix.length()));
        }

        // JSON field "key": value sem parser completo
        return {};
    }

    static juce::String queryStringParam (const Request& req, const char* key)
    {
        juce::String v = queryParam (req, key).trim();
        if (v.startsWithChar ('"') && v.endsWithChar ('"') && v.length() >= 2)
            v = v.substring (1, v.length() - 1);
        return v;
    }

    static juce::String instanceParam (const Request& req)
    {
        juce::String id = queryStringParam (req, "instance");
        if (id.isEmpty()) id = queryStringParam (req, "instanceId");
        if (id.isEmpty()) id = queryStringParam (req, "sessionId");
        if (id.isEmpty()) id = queryStringParam (req, "client");
        if (id.isEmpty()) id = "default";
        if (id.length() > 64) id = id.substring (0, 64);
        return id;
    }

    // Índice de query/body: ausente, não-numérico ou absurdo -> -1 (inválido).
    // (getIntValue() de "" devolve 0: sem isto, POST sem index tocava a região 0.)
    static int queryIndexParam (const Request& req, const char* key)
    {
        juce::String v = queryParam (req, key).trim();

        // queryParam serializa valores JSON; string numérica chega como \"4\".
        if (v.startsWithChar ('"') && v.endsWithChar ('"') && v.length() >= 2)
            v = v.substring (1, v.length() - 1).trim();

        if (v.isEmpty() || v.length() > 6)
            return -1;

        const long long n = v.getLargeIntValue();
        return (n >= -100000 && n <= 100000) ? (int) n : -1;
    }

    bool remoteSessionMatches (const Request& req) const
    {
        if (sessionToken.isEmpty())
            return false;

        const juce::String supplied = queryStringParam (req, "remoteSession");
        return supplied.isNotEmpty() && supplied == sessionToken;
    }

    void writeReloadRequiredResponse (juce::StreamingSocket& client)
    {
        juce::String body;
        body << "{\"error\":\"reload_required\",";
        body << juce::String::fromUTF8 ("\"message\":\"Modo Show foi fechado; recarregue a página.\"}");
        writeResponse (client, 410, "application/json; charset=utf-8", body);
    }

    void writeInstanceLimitResponse (juce::StreamingSocket& client)
    {
        writeResponse (client, 429, "application/json; charset=utf-8",
            juce::String::fromUTF8 ("{\"error\":\"instance_limit\",\"maxInstances\":10,"
                                   "\"message\":\"Limite de 10 instâncias simultâneas.\","
                                   "\"retryAfterMs\":5000}"));
    }

    template <typename Fn>
    juce::var callOnMessageThread (Fn&& fn)
    {
        auto* mm = juce::MessageManager::getInstanceWithoutCreating();

        if (mm == nullptr)
            return fn();

        if (mm->isThisTheMessageThread())
            return fn();

        // Semáforo próprio com timeout: durante o stop(), a thread de mensagens
        // está dentro de stopThread() e nunca roda o callback — com o antigo
        // callFunctionOnMessageThread isto era deadlock até o force-kill.
        // shared_ptr mantém a chamada viva mesmo se o timeout estourar antes
        // de ela rodar (o resultado atrasado é simplesmente descartado).
        struct Call
        {
            explicit Call (Fn&& f) : fn (std::forward<Fn> (f)) {}

            Fn fn;
            juce::var result;
            juce::WaitableEvent done;
        };

        auto call = std::make_shared<Call> (std::forward<Fn> (fn));

        mm->callAsync ([call]
        {
            call->result = call->fn();
            call->done.signal();
        });

        if (call->done.wait (2000))
            return call->result;

        return {};   // timeout (shutdown): responde vazio em vez de travar/morrer
    }

    static bool isVersionedMutationPath (const juce::String& path)
    {
        // Só configuração do show entra no controle de versão; monitor
        // pessoal (faders por instância) e transporte ficam livres.
        return path == "/api/show/order" || path == "/api/show/move"
            || path == "/api/show/region-pause" || path == "/api/show/region-end-action"
            || path == "/api/show/quick-volume" || path == "/api/screen-mode";
    }

    bool expectedVersionMatches (const Request& req) const
    {
        juce::String expected = queryStringParam (req, "expectedVersion");

        if (expected.isEmpty()) expected = queryStringParam (req, "baseVersion");
        if (expected.isEmpty()) expected = queryStringParam (req, "version");

        if (expected.isEmpty())
        {
            juce::String ifMatch = headerValue (req.headers.joinIntoString ("\n"), "If-Match").trim();
            if (ifMatch.startsWith ("W/")) ifMatch = ifMatch.substring (2).trim();
            if (ifMatch.startsWithChar ('"')) ifMatch = ifMatch.substring (1);
            if (ifMatch.endsWithChar ('"')) ifMatch = ifMatch.dropLastCharacters (1);
            expected = ifMatch.trim();
        }

        if (expected.isEmpty())
            return true;   // cliente antigo sem versão: aceita (compatível)

        if (expected.length() > 20 || ! expected.containsOnly ("0123456789"))
            return false;

        const juce::uint64 got = (juce::uint64) expected.getLargeIntValue();
        return got == stateVersion.load (std::memory_order_acquire);
    }

    void writeConflictResponse (juce::StreamingSocket& client)
    {
        const auto current = stateVersion.load (std::memory_order_acquire);
        juce::String body;
        body << "{\"error\":\"version_conflict\",\"stateVersion\":"
             << juce::String ((juce::int64) current)
             << ",\"message\":"
             << juce::JSON::toString (juce::var (juce::String::fromUTF8 (
                    "Estado alterado em outro dispositivo; recarregando o estado atual.")))
             << "}";
        writeResponse (client, 409, "application/json; charset=utf-8", body,
                       "ETag: \"" + juce::String ((juce::int64) current) + "\"\r\n", true);
    }

    void handleRequest (juce::StreamingSocket& client, const Request& req)
    {
        if (req.method == "POST")
        {
            const juce::CriticalSection::ScopedLockType sl (writeLock);

            if (isVersionedMutationPath (req.path) && ! expectedVersionMatches (req))
            {
                writeConflictResponse (client);
                return;
            }

            const bool versioned = isVersionedMutationPath (req.path);

            // Incrementa antes de responder para que o corpo {"ok":true,
            // "stateVersion":N} já traga a versão nova; se a validação do
            // endpoint falhar (400/403), desfaz o incremento.
            if (versioned)
                stateVersion.fetch_add (1, std::memory_order_acq_rel);

            lastResponseStatus = 0;
            handleRequestInner (client, req);

            if (versioned && lastResponseStatus != 200)
                stateVersion.fetch_sub (1, std::memory_order_acq_rel);

            return;
        }

        handleRequestInner (client, req);
    }

    void writeOk (juce::StreamingSocket& client)
    {
        juce::String body;
        body << "{\"ok\":true,\"stateVersion\":"
             << juce::String ((juce::int64) stateVersion.load (std::memory_order_acquire)) << "}";
        writeResponse (client, 200, "application/json; charset=utf-8", body, {}, true);
    }

    void handleRequestInner (juce::StreamingSocket& client, const Request& req)
    {
        if (req.method == "OPTIONS")
        {
            writeResponse (client, 204, "text/plain; charset=utf-8", "");
            return;
        }

        // Sessão remota inválida: fechou Modo Show / reabriu / página antiga; recarregar `/show`.
        if (req.method != "OPTIONS" && req.path.startsWith ("/api/") && ! remoteSessionMatches (req))
        {
            writeReloadRequiredResponse (client);
            return;
        }

        // Anti-CSRF simples: POST de outra origem (página maliciosa na mesma rede) é recusado.
        if (req.method == "POST")
        {
            const juce::String origin = headerValue (req.headers.joinIntoString ("\n"), "Origin");
            const juce::String host = headerValue (req.headers.joinIntoString ("\n"), "Host");

            if (origin.isNotEmpty() && host.isNotEmpty()
                 && ! origin.startsWithIgnoreCase ("http://" + host)
                 && ! origin.startsWithIgnoreCase ("https://" + host))
            {
                writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"forbidden origin\"}");
                return;
            }
        }

        if (req.method == "GET" && req.path == "/show")
        {
            juce::String remotePage = mobilePage();
            remotePage = remotePage.replace ("__REMOTE_SESSION_VALUE__", sessionToken);
            writeResponse (client, 200, "text/html; charset=utf-8", remotePage, {}, true);
            return;
        }

        if (req.method == "GET" && req.path == "/")
        {
            // `/` também abre a página; usuário pediu `/show`.
            juce::String remotePage = mobilePage();
            remotePage = remotePage.replace ("__REMOTE_SESSION_VALUE__", sessionToken);
            writeResponse (client, 200, "text/html; charset=utf-8", remotePage, {}, true);
            return;
        }

        if (req.method == "GET" && (req.path == "/api/show" || req.path == "/api/state"))
        {
            const juce::String instanceId = instanceParam (req);
            auto state = callOnMessageThread ([this, instanceId]() -> juce::var
                                              {
                                                  return callbacks.getState ? callbacks.getState (instanceId) : juce::var();
                                              });

            if (state.isObject())
            {
                auto* obj = state.getDynamicObject();
                if (obj != nullptr && obj->hasProperty ("instanceLimit"))
                {
                    writeInstanceLimitResponse (client);
                    return;
                }

                const auto version = stateVersion.load (std::memory_order_acquire);
                if (obj != nullptr)
                    obj->setProperty ("stateVersion", (juce::int64) version);

                writeResponse (client, 200, "application/json; charset=utf-8", juce::JSON::toString (state),
                               "ETag: \"" + juce::String ((juce::int64) version) + "\"\r\n", true);
                return;
            }

            writeResponse (client, 200, "application/json; charset=utf-8", juce::JSON::toString (state), {}, true);
            return;
        }

        if (req.method == "POST" && req.path == "/api/leave")
        {
            const juce::String instanceId = instanceParam (req);
            callOnMessageThread ([this, instanceId]() -> juce::var
                                 {
                                     if (callbacks.leaveInstance) callbacks.leaveInstance (instanceId);
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/play")
        {
            const int index = queryIndexParam (req, "index");

            if (index < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid index\"}");
                return;
            }

            callOnMessageThread ([this, index]() -> juce::var
                                 {
                                     if (callbacks.playRegion) callbacks.playRegion (index);
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/record")
        {
            const int index = queryIndexParam (req, "index");

            if (index < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid index\"}");
                return;
            }

            callOnMessageThread ([this, index]() -> juce::var
                                 {
                                     if (callbacks.recordRegion) callbacks.recordRegion (index);
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        // Top remoto Tocar/Gravar: sequência inteira na ordem da playlist.
        if (req.method == "POST" && (req.path == "/api/show/play-all" || req.path == "/api/show/record-all" || req.path == "/api/show/sequence"))
        {
            const bool record = req.path == "/api/show/record-all"
                             || queryParam (req, "record").equalsIgnoreCase ("true")
                             || queryParam (req, "record").getIntValue() == 1;

            callOnMessageThread ([this, record]() -> juce::var
                                 {
                                     if (callbacks.startSequence) callbacks.startSequence (record);
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/stop")
        {
            callOnMessageThread ([this]() -> juce::var
                                 {
                                     if (callbacks.stop) callbacks.stop();
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/panic")
        {
            callOnMessageThread ([this]() -> juce::var
                                 {
                                     if (callbacks.panic) callbacks.panic();
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        if (req.method == "GET" && req.path == "/manifest.json")
        {
            writeResponse (client, 200, "application/manifest+json; charset=utf-8", manifestJson(), {}, true);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/move")
        {
            const int from = queryIndexParam (req, "from");
            int to = queryIndexParam (req, "to");

            const juce::String delta = queryParam (req, "delta");
            if (to < 0 && delta.isNotEmpty() && delta.trim().length() <= 6)
                to = (int) juce::jlimit<long long> (0, 100000, (long long) from + delta.getLargeIntValue());

            if (from < 0 || to < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid from/to\"}");
                return;
            }

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, from, to]() -> bool
                                 {
                                     if (callbacks.canAccessShow && ! callbacks.canAccessShow (instanceId))
                                         return false;
                                     if (callbacks.moveRegion) callbacks.moveRegion (from, to);
                                     return true;
                                 });
            if (! accepted) { writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}"); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/monitor/level")
        {
            int channel = queryIndexParam (req, "channel");
            if (channel < 0) channel = queryIndexParam (req, "index");
            if (channel < 0) channel = queryIndexParam (req, "source");
            if (channel < 0) channel = queryIndexParam (req, "sourceId");
            if (channel < 0) channel = queryIndexParam (req, "id");

            int bus = queryIndexParam (req, "bus");
            if (bus < 0) bus = queryIndexParam (req, "busId");
            if (bus < 0) bus = queryIndexParam (req, "outputId");
            if (bus < 0) bus = queryIndexParam (req, "target");

            if (channel < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid channel\"}");
                return;
            }

            // If no bus was sent, `setMonitorBus` selected it server-side.
            if (bus < 0) bus = -1;   // currently selected; callback can read selectedBus
            juce::String valueText = queryParam (req, "value");
            if (valueText.isEmpty()) valueText = queryParam (req, "level");
            if (valueText.isEmpty()) valueText = queryParam (req, "sendLevel");
            if (valueText.isEmpty()) valueText = queryParam (req, "fader");

            if (valueText.isEmpty())
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid value\"}");
                return;
            }

            const double rawValue = valueText.getDoubleValue();
            if (! std::isfinite (rawValue))
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid value\"}");
                return;
            }

            const float value = (float) juce::jlimit (0.0, 1.0, rawValue);
            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, channel, bus, value]() -> bool
                                 {
                                     return callbacks.setChannelMonitorSend
                                         ? callbacks.setChannelMonitorSend (instanceId, channel, bus, value)
                                         : true;
                                 });
            if (! accepted) { writeInstanceLimitResponse (client); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/monitor/volume")
        {
            int bus = queryIndexParam (req, "bus");
            if (bus < 0) bus = queryIndexParam (req, "busId");
            if (bus < 0) bus = queryIndexParam (req, "outputId");
            if (bus < 0) bus = queryIndexParam (req, "target");
            if (bus < 0) bus = -1;   // currently selected; callback can read selectedBus

            juce::String valueText = queryParam (req, "value");
            if (valueText.isEmpty()) valueText = queryParam (req, "volume");
            if (valueText.isEmpty()) valueText = queryParam (req, "level");
            if (valueText.isEmpty()) valueText = queryParam (req, "fader");

            if (valueText.isEmpty())
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid value\"}");
                return;
            }

            const double rawValue = valueText.getDoubleValue();
            if (! std::isfinite (rawValue))
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid value\"}");
                return;
            }

            const float value = (float) juce::jlimit (0.0, 1.0, rawValue);
            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, bus, value]() -> bool
                                 {
                                     return callbacks.setMonitorBusVolume
                                         ? callbacks.setMonitorBusVolume (instanceId, bus, value)
                                         : true;
                                 });
            if (! accepted) { writeInstanceLimitResponse (client); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/monitor/bus")
        {
            int bus = queryIndexParam (req, "bus");
            if (bus < 0) bus = queryIndexParam (req, "busId");
            if (bus < 0) bus = queryIndexParam (req, "outputId");
            if (bus < 0) bus = queryIndexParam (req, "target");
            if (bus < 0) bus = queryIndexParam (req, "id");

            if (bus < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid bus\"}");
                return;
            }

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, bus]() -> bool
                                 {
                                     return callbacks.setMonitorBus
                                         ? callbacks.setMonitorBus (instanceId, bus)
                                         : true;
                                 });
            if (! accepted) { writeInstanceLimitResponse (client); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/screen-mode")
        {
            juce::String mode = queryStringParam (req, "mode");
            if (mode.isEmpty()) mode = queryStringParam (req, "screenMode");
            if (mode.isEmpty()) mode = queryStringParam (req, "value");

            if (mode != "MONITOR_ONLY" && mode != "BOTH" && mode != "SHOW_ONLY")
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid mode\"}");
                return;
            }

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, mode]() -> bool
                                 {
                                     return callbacks.setScreenMode
                                         ? callbacks.setScreenMode (instanceId, mode)
                                         : true;
                                 });
            if (! accepted)
            {
                writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}");
                return;
            }

            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/order")
        {
            const juce::String instanceId = instanceParam (req);
            std::vector<int> order;
            juce::StringArray orderText;

            const juce::String orderJson = queryParam (req, "order");

            if (orderJson.trimStart().startsWithChar ('['))
            {
                auto v = juce::JSON::parse (orderJson);
                if (v.isArray())
                {
                    for (const auto& item : *v.getArray())
                    {
                        const double dv = item.isDouble() ? (double) item
                                                          : (double) (long long) item;

                        if (dv == dv && dv >= -100000.0 && dv <= 100000.0)
                            order.push_back ((int) dv);
                    }
                }
            }

            if (order.empty())
            {
                // form: order=0&order=1&... ou order=0,1,2
                orderText.addTokens (orderJson, ",", "");
                for (auto s : orderText)
                    if (s.trim().length() <= 6)
                        order.push_back (s.trim().getIntValue());
            }

            const bool accepted = (bool) callOnMessageThread ([this, instanceId, order]() -> bool
                                 {
                                     if (callbacks.canAccessShow && ! callbacks.canAccessShow (instanceId))
                                         return false;
                                     if (callbacks.setOrder) callbacks.setOrder (order);
                                     return true;
                                 });
            if (! accepted) { writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}"); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/region-pause")
        {
            int regionIndex = queryIndexParam (req, "index");
            if (regionIndex < 0) regionIndex = queryIndexParam (req, "regionIndex");
            if (regionIndex < 0) regionIndex = queryIndexParam (req, "region");

            int pauseAfterSec = queryIndexParam (req, "pauseAfterSec");
            if (pauseAfterSec < 0) pauseAfterSec = queryIndexParam (req, "seconds");
            if (pauseAfterSec < 0) pauseAfterSec = queryIndexParam (req, "value");
            pauseAfterSec = juce::jlimit (0, 999, pauseAfterSec < 0 ? 0 : pauseAfterSec);

            if (regionIndex < 0)
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid region\"}");
                return;
            }

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, regionIndex, pauseAfterSec]() -> bool
                                 {
                                     if (callbacks.canAccessShow && ! callbacks.canAccessShow (instanceId))
                                         return false;
                                     if (callbacks.setRegionPause) callbacks.setRegionPause (regionIndex, pauseAfterSec);
                                     return true;
                                 });
            if (! accepted) { writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}"); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/region-end-action")
        {
            int regionEndAction = queryIndexParam (req, "regionEndAction");
            if (regionEndAction < 0) regionEndAction = queryIndexParam (req, "action");
            if (regionEndAction < 0) regionEndAction = queryIndexParam (req, "value");
            regionEndAction = juce::jlimit (0, 3, regionEndAction < 0 ? 0 : regionEndAction);

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, regionEndAction]() -> bool
                                 {
                                     if (callbacks.canAccessShow && ! callbacks.canAccessShow (instanceId))
                                         return false;
                                     if (callbacks.setRegionEndAction) callbacks.setRegionEndAction (regionEndAction);
                                     return true;
                                 });
            if (! accepted) { writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}"); return; }
            writeOk (client);
            return;
        }

        // Volume rápido de Click/Guia/VS: {role:"click|guia|vs", valueDb:-6.0}
        if (req.method == "POST" && req.path == "/api/show/quick-volume")
        {
            const juce::String role = queryStringParam (req, "role");
            const int roleIndex = role.equalsIgnoreCase ("click") ? 0
                                : role.equalsIgnoreCase ("guia")  ? 1
                                : role.equalsIgnoreCase ("vs")    ? 2 : -1;
            const juce::String valueText = queryParam (req, "valueDb").trim();
            const double valueDb = juce::jlimit (-100.0, 12.0, valueText.getDoubleValue());

            if (roleIndex < 0 || valueText.isEmpty())
            {
                writeResponse (client, 400, "application/json; charset=utf-8", "{\"error\":\"invalid role/value\"}");
                return;
            }

            const juce::String instanceId = instanceParam (req);
            const bool accepted = (bool) callOnMessageThread ([this, instanceId, roleIndex, valueDb]() -> bool
                                 {
                                     if (callbacks.canAccessShow && ! callbacks.canAccessShow (instanceId))
                                         return false;
                                     if (callbacks.setQuickVolume) callbacks.setQuickVolume (roleIndex, valueDb);
                                     return true;
                                 });
            if (! accepted) { writeResponse (client, 403, "application/json; charset=utf-8", "{\"error\":\"show_access_denied\"}"); return; }
            writeOk (client);
            return;
        }

        if (req.method == "POST" && req.path == "/api/show/clock-reset")
        {
            callOnMessageThread ([this]() -> juce::var
                                 {
                                     if (callbacks.resetShowClock) callbacks.resetShowClock();
                                     return {};
                                 });
            writeOk (client);
            return;
        }

        writeResponse (client, 404, "application/json; charset=utf-8", "{\"error\":\"not found\"}");
    }

    void writeResponse (juce::StreamingSocket& client, int status, const juce::String& contentType,
                        const juce::String& body, const juce::String& extraHeaders = {}, bool noCache = false)
    {
        lastResponseStatus = status;

        const juce::String statusText = status == 200 ? "OK"
                                      : status == 204 ? "No Content"
                                      : status == 400 ? "Bad Request"
                                      : status == 403 ? "Forbidden"
                                      : status == 409 ? "Conflict"
                                      : status == 404 ? "Not Found"
                                      : status == 410 ? "Gone"
                                      : status == 429 ? "Too Many Requests"
                                      : "OK";

        juce::String headers;
        headers << "HTTP/1.1 " << status << " " << statusText << "\r\n";
        headers << "Content-Type: " << contentType << "\r\n";
        headers << "Content-Length: " << (int) body.getNumBytesAsUTF8() << "\r\n";
        headers << "Connection: close\r\n";
        headers << "Access-Control-Allow-Origin: *\r\n";
        headers << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
        headers << "Access-Control-Allow-Headers: Content-Type\r\n";

        if (noCache)
            headers << "Cache-Control: no-store\r\n";

        if (extraHeaders.isNotEmpty())
            headers << extraHeaders;

        headers << "\r\n";

        const juce::String response = headers + body;
        const char* raw = response.toRawUTF8();
        const int len = (int) response.getNumBytesAsUTF8();

        int written = 0;
        while (written < len)
        {
            const int n = client.write (raw + written, len - written);
            if (n <= 0) break;
            written += n;
        }
    }

    // Manifest PWA: permite "Adicionar à Tela de Início" no iOS/Android para o
    // Modo Show ficar em tela cheia (kit de palco). Ícone inline (SVG data URI)
    // para não depender de arquivos externos.
    static juce::String manifestJson()
    {
        static const char* kIconSvg =
            "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 192 192'%3E"
            "%3Crect width='192' height='192' rx='32' fill='%2312151B'/%3E"
            "%3Crect x='24' y='128' width='28' height='40' rx='4' fill='%2338BDF8'/%3E"
            "%3Crect x='64' y='96' width='28' height='72' rx='4' fill='%2338BDF8'/%3E"
            "%3Crect x='104' y='64' width='28' height='104' rx='4' fill='%2322C55E'/%3E"
            "%3Crect x='144' y='40' width='28' height='128' rx='4' fill='%2338BDF8'/%3E"
            "%3C/svg%3E";

        juce::String s;
        s << "{\n"
          << "  \"name\": \"MR18 DAW - Modo Show\",\n"
          << "  \"short_name\": \"MR18 Show\",\n"
          << "  \"description\": \"Controle remoto do Modo Show e monitoracao in-ear da MR18.\",\n"
          << "  \"start_url\": \"/show\",\n"
          << "  \"scope\": \"/\",\n"
          << "  \"display\": \"standalone\",\n"
          << "  \"orientation\": \"any\",\n"
          << "  \"background_color\": \"#12151B\",\n"
          << "  \"theme_color\": \"#12151B\",\n"
          << "  \"lang\": \"pt-BR\",\n"
          << "  \"icons\": [\n"
          << "    { \"src\": \"" << kIconSvg << "\", \"sizes\": \"192x192\", \"type\": \"image/svg+xml\", \"purpose\": \"any maskable\" }\n"
          << "  ]\n"
          << "}\n";
        return s;
    }

    static juce::String mobilePage()
    {
        // fromUTF8: o literal tem acentos em UTF-8; o construtor juce::String(const char*)
        // interpreta os bytes como ASCII e dobraria a codificação ("Ã£" no navegador).
        return juce::String::fromUTF8 (R"HTML(<!doctype html>
<html lang="pt-BR">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<meta name="theme-color" content="#12151B">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<meta name="mobile-web-app-capable" content="yes">
<link rel="manifest" href="/manifest.json">
<title>Modo Show</title>
<style>
:root{color-scheme:dark;--bg:#12151B;--panel:#181C24;--fg:#E6EDF3;--muted:#94A3B8;--accent:#38BDF8;--rec:#EF4444;--ok:#22C55E}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
header{position:sticky;top:0;background:var(--panel);padding:10px;z-index:2;border-bottom:1px solid #2C3442}
h1{font-size:18px;margin:0 0 8px}
#project{font-size:14px;color:var(--muted)}
#status{font-size:13px;color:var(--muted);margin-top:4px;min-height:18px}
#list{padding:8px;margin:0;list-style:none}
li{background:var(--panel);margin:6px 0;border-radius:8px;overflow:hidden;border:1px solid #2C3442}
.row{display:flex;gap:8px;align-items:center;min-height:48px;padding:6px 8px}
.info{flex:1;min-width:0}
.num{font-size:14px;font-weight:700;color:var(--muted);min-width:28px;text-align:right}
.rowbtns{display:flex;gap:6px;flex:none}
.rowbtns button{min-height:44px;padding:8px 10px;min-width:56px;font-size:14px}
.name{font-size:16px;font-weight:600;white-space:normal;overflow-wrap:anywhere;overflow:visible}
.meta{font-size:12px;color:var(--muted);margin-top:3px}
.swatch{width:8px;align-self:stretch}
button{appearance:none;border:0;border-radius:8px;background:#33424b;color:var(--fg);font-size:16px;padding:12px;min-height:44px}
button:active{filter:brightness(1.2)}
button.organizing{opacity:.55;filter:grayscale(.25);outline:2px solid var(--accent)}
body.organizing li.organizing{cursor:move;outline:1px dashed #2C3442;touch-action:none}
body.organizing li.dropTarget{outline:2px solid var(--accent);background:#263742}
button.primary{background:var(--accent);color:#061018;font-weight:700}
button.rec{background:var(--rec);color:#fff;font-weight:700}
button.move{min-width:44px;padding:8px;font-size:18px}
.btns{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
.btns button{flex:1;min-width:120px}
.order{display:flex;flex-direction:column;justify-content:center;gap:4px;padding:6px;background:#263138}
.order button{min-height:34px;padding:4px}
.empty{padding:24px;text-align:center;color:var(--muted)}
.mark{display:flex;align-items:center;justify-content:center;color:var(--ok);font-size:24px;font-weight:700;min-width:28px;flex:none}
li.checked{border-color:var(--ok);box-shadow:inset 0 0 0 1px var(--ok)}
li.current{border:2px solid var(--ok);background:#1d3325}
li.next{border:2px solid #d9a441;background:#332e1d}
.badge{display:inline-block;font-size:12px;font-weight:700;border-radius:10px;padding:2px 10px;margin-left:8px;vertical-align:middle}
.badge.now{background:var(--ok);color:#04150a}
.badge.next{background:#d9a441;color:#241a02}
#nowNext{display:none;font-size:16px;font-weight:700;line-height:1.35;margin-top:8px;padding:10px;border-radius:8px;background:#1d3325;border:2px solid var(--ok);color:#b7f4cd}
#nowNext.show{display:block}
#nowNext .nxt{display:block;color:#ffd27a;font-size:14px;margin-top:2px}
#panicRow{display:flex;gap:8px;align-items:center;margin-top:8px}
#panic{flex:1;background:var(--rec);color:#fff;font-weight:700;letter-spacing:.5px;border:2px solid #7f1d1d}
#panic.armed{background:#fff;color:var(--rec);animation:panicPulse .5s ease-in-out infinite alternate}
@keyframes panicPulse{from{box-shadow:0 0 0 0 rgba(239,68,68,.9)}to{box-shadow:0 0 0 8px rgba(239,68,68,0)}}
#panicHint{font-size:11px;color:var(--muted);flex:none;max-width:38%;line-height:1.25}
#wakeDot{display:inline-block;width:7px;height:7px;border-radius:50%;background:#33424b;margin-left:6px;vertical-align:middle}
#wakeDot.on{background:var(--ok)}
#showClockRow{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin-top:6px;padding:6px 8px;background:var(--panel);border:1px solid #2C3442;border-radius:8px;font-size:13px;color:#FBBF24}
#showClockRow span{font-variant-numeric:tabular-nums}
#showClockRow button{margin-left:auto;min-height:30px;padding:4px 12px;font-size:13px}
#quickMix{margin:6px 8px;padding:8px;background:var(--panel);border:1px solid #2C3442;border-radius:8px;display:flex;flex-direction:column;gap:6px}
.quickRow{display:flex;gap:8px;align-items:center;min-width:0}
.quickRow label{min-width:44px;font-size:13px;color:var(--muted)}
.quickRow input[type=range]{flex:1;min-width:60px}
.quickRow .val{min-width:64px;text-align:right;font-variant-numeric:tabular-nums;font-size:13px;color:var(--fg)}
.quickRow .val.missing{color:var(--muted)}
#onboarding{background:var(--panel);border:1px solid #2C3442;border-radius:12px;margin:12px;padding:14px}
#onboarding h2{font-size:18px;margin:0 0 10px}
#onboarding label{display:block;margin:10px 0;font-size:14px;color:var(--muted)}
#onboarding input,#onboarding select{display:block;width:100%;margin-top:4px;padding:10px;border-radius:8px;border:1px solid #2C3442;background:#141a1e;color:var(--fg);font-size:16px}
#consoleInfo{font-size:13px;color:var(--muted);margin-bottom:8px;line-height:1.35}
#layout{min-height:30vh}
#layout section{min-width:0}
#showPane,#monitorPane{min-width:0}
#monitorPane{background:var(--panel);border:1px solid #2C3442;border-radius:8px;margin:8px;padding:12px;color:var(--muted);font-size:14px;line-height:1.4}
#monitorPane h2{font-size:17px;color:var(--fg);margin:0 0 8px}
#monitorPane .picked{color:var(--fg);font-weight:700;margin:8px 0}
#modeBar{display:flex;gap:8px;flex-wrap:wrap;margin:8px 0}
#modeBar select{flex:1;min-width:180px;padding:10px;border-radius:8px;background:#141a1e;color:var(--fg);border:1px solid #2C3442}
#monitorBusVolumeRow{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin:10px 0}
#monitorBusVolumeRow label{min-width:140px;color:var(--muted);font-size:13px}
#monitorBusVolumeRow input{flex:1;min-width:160px}
#monitorBusVolumeText{min-width:72px;color:var(--fg);font-variant-numeric:tabular-nums}
#monitorChannels{display:flex;gap:10px;overflow-x:auto;padding:10px 2px;align-items:stretch;min-height:260px}
.monitorChannelStrip{min-width:78px;max-width:92px;background:#141a1e;border:1px solid #2C3442;border-radius:10px;padding:8px 6px;display:flex;flex-direction:column;align-items:center;gap:8px;flex:0 0 auto}
.monitorChannelName{font-size:12px;color:var(--fg);text-align:center;min-height:34px;display:flex;align-items:center;justify-content:center;line-height:1.2;word-break:break-word;width:100%}
.monitorFaderWrap{display:flex;gap:8px;align-items:flex-end;height:220px}
.monitorFader{writing-mode:vertical-lr;direction:rtl;-webkit-appearance:none;appearance:none;width:34px;height:220px;background:transparent;padding:0;margin:0;cursor:pointer}
.monitorFader::-webkit-slider-runnable-track{width:8px;height:220px;background:#33424b;border-radius:6px;border:1px solid #2C3442}
.monitorFader::-webkit-slider-thumb{-webkit-appearance:none;width:28px;height:14px;border-radius:4px;background:#d7e3ea;border:1px solid #8ea2af;margin-left:-10px;box-shadow:0 1px 2px rgba(0,0,0,.4)}
.monitorFader:disabled{opacity:.45;cursor:default}
.monitorChannelValue{font-size:12px;color:var(--muted);font-variant-numeric:tabular-nums;min-height:16px}
#layout.mode-both{display:grid;grid-template-columns:1fr 1fr;gap:8px}
#layout.mode-both #monitorPane{border-left:2px solid var(--accent)}
#layout.mode-monitor-only{display:block}
#layout.mode-monitor-only #showPane{display:none}
#layout.mode-monitor-only #monitorPane{margin:8px}
#layout.mode-show-only{display:block}
#layout.mode-show-only #monitorPane{display:none}
#onboarding[hidden]{display:none}
@media(max-width:700px){#layout.mode-both{grid-template-columns:1fr}#layout.mode-both #monitorPane{border-left:1px solid #2C3442;border-top:2px solid var(--accent)}.rowbtns button{min-width:48px;padding:8px 6px}.monitorFaderWrap,.monitorFader{height:190px}}
@media(min-width:1100px){#layout.mode-both{grid-template-columns:minmax(0,3fr) minmax(0,2fr);gap:10px}#monitorPane{margin:10px 6px 10px 10px}#showPane{margin:10px 10px 10px 6px}}
@media(min-width:768px) and (max-width:1099px){#layout.mode-both{grid-template-columns:1fr;gap:6px}#monitorPane{margin:6px 8px}#monitorChannels{min-height:220px}button{min-height:46px}}
@media(max-width:767px){header{padding:8px}button{min-height:46px;font-size:15px}#monitorPane{margin:6px;padding:10px}#monitorChannels{min-height:180px;gap:6px}#modeBar{flex-wrap:wrap}}
a{color:var(--accent)}
button:hover{background:#272E3B}
li:hover{background:#1F242E}
li.active{background:#272E3B;border-left:3px solid var(--accent)}
button:focus-visible,select:focus-visible,input:focus-visible,a:focus-visible{outline:2px solid var(--accent);outline-offset:1px}
.bpm,.time,.dur,.mono{font-variant-numeric:tabular-nums;font-family:ui-monospace,SFMono-Regular,Menlo,monospace}
</style>
</head>
<body>
<header>
<div id="modeBar">
<div id="modeBarBus">
<label for="monitorBus" style="color:var(--muted);font-size:14px;min-width:120px">Bus</label>
<select id="monitorBus" onchange="setMonitorBus(this.value)"></select>
</div>
<div id="modeBarLayout" hidden>
<label for="screenMode" style="color:var(--muted);font-size:14px;min-width:120px">Layout</label>
<select id="screenMode" onchange="setScreenMode(this.value)">
<option value="BOTH">Modo Show + In Ear</option>
<option value="MONITOR_ONLY" selected>In Ear</option>
<option value="SHOW_ONLY">Modo Show only</option>
</select>
<div id="regionEndActionRemoteRow">
<label for="regionEndAction">Ao fim da região</label>
<select id="regionEndAction" onchange="setRegionEndAction(this.value)">
<option value="0">Parar</option>
<option value="1">Loopar região</option>
<option value="2">Avançar para próxima região</option>
<option value="3">Tocar faixa e parar</option>
</select>
</div>
</div>
<div id="project" hidden></div>
<div id="status" hidden>Carregando...</div>
<div id="panicRow">
<button id="panic" type="button" onclick="panicTap()">PÂNICO — Parar tudo</button>
<span id="panicHint">Toque 2x: para o show + bypass geral (sinal seco)<span id="wakeDot" title="Wake Lock ativo: a tela não apaga durante o show"></span></span>
</div>
</header>
<div id="layout" class="mode-monitor-only">
<section id="showPane">
<div class="btns" id="showActions">
<button class="primary" onclick="act('play')">Tocar</button>
<button class="rec" onclick="act('record')">Gravar</button>
<button onclick="act('stop')">Parar</button>
<button id="organizeButton" type="button" onclick="toggleOrganize(event)">Organizar</button>
<button onclick="load()">Atualizar</button>
</div>
<div id="nowNext"></div>
<div id="showClockRow" class="mono"><span id="showRemaining">Restante --:--</span><span id="showElapsed">Show 00:00:00</span><button type="button" onclick="resetShowClock()">Zerar</button></div>
<div id="quickMix"></div>
<ul id="list"></ul>
<div id="showTotal"></div>
</section>
<section id="monitorPane">
<h2>In Ear</h2>
<div id="monitorConsole"></div>
<div id="monitorPicked" class="picked"></div>
<div id="monitorControls">
<div id="monitorBusVolumeRow">
<label for="monitorBusVolume">Volume geral do bus</label>
<input id="monitorBusVolume" type="range" min="0" max="1" step="0.001" value="1" oninput="setMonitorBusVolume(this.value)">
<span id="monitorBusVolumeText">0.0 dB</span>
</div>
<div id="monitorBody">Selecione seu canal e mix pessoal. Controles de faders serão liberados somente com `AUX`, `send`, `output` + `OSC` verificados.</div>
<div id="monitorChannels"></div>
</div>
</section>
</div>
<div id="showTotal"></div>
<script>
window.__REMOTE_SESSION__='__REMOTE_SESSION_VALUE__';
let order=[], regs=[], selected=null, active=false, organizing=false, dragPos=null, dragActive=false, ptrDrag=null, checked=[], nowReg=-1, nextReg=-1, remainingSec=-1, nowName='', nextName='';
let consoleState={}, channels=[], monitorState={}, screenMode='MONITOR_ONLY', monitorSelection={}, instanceId='default', regionEndAction=0;
let monitorFaderActive=false, monitorSendTimers={}, busLocked=false, canAccessShow=false;
let quickMix={}, showElapsedSec=0;
let stateVersion=0, offline=false, reconnectAttempts=0, reconnectTimer=null, reloadScheduled=false, conflictNotice='';
const REQUEST_TIMEOUT_MS=8000;
try{
 const urlParams=new URLSearchParams(window.location.search);
 instanceId=urlParams.get('instance')||urlParams.get('instanceId')||'';
 if(!instanceId)instanceId='mr18-'+Math.random().toString(36).slice(2)+'-'+Date.now().toString(36);
 sessionStorage.setItem('mr18InstanceId',instanceId);
}catch(e){instanceId='default';screenMode='MONITOR_ONLY';}
const fmt=s=>{s=Math.max(0,s||0);const sec=Math.floor(s);const ms=Math.round((s-sec)*1000);return String(Math.floor(sec/60)).padStart(2,'0')+':'+String(sec%60).padStart(2,'0')+'.'+String(ms).padStart(3,'0');};
function dbText(db){db=Number(db);return db<=-89.9?'-\u221e dB':db.toFixed(1)+' dB';}
function fmtHms(s){s=Math.max(0,Math.floor(s||0));return String(Math.floor(s/3600)).padStart(2,'0')+':'+String(Math.floor(s/60)%60).padStart(2,'0')+':'+String(s%60).padStart(2,'0');}
function renderShowClock(){const rem=document.getElementById('showRemaining');if(rem)rem.textContent='Restante '+(remainingSec>=0?fmt(remainingSec):'--:--');const el=document.getElementById('showElapsed');if(el)el.textContent='Show '+fmtHms(showElapsedSec);}
function renderQuickMix(){const box=document.getElementById('quickMix');if(!box)return;[['click','Click'],['guia','Guia'],['vs','VS']].forEach(([key,label])=>{const q=quickMix[key]||{};const found=!!q.found;const db=Number(q.volumeDb||0);let row=box.querySelector('[data-role="'+key+'"]');if(!row){row=document.createElement('div');row.className='quickRow';row.dataset.role=key;row.innerHTML='<label></label><input type="range" min="-100" max="12" step="0.1"><span class="val"></span>';const rg=row.querySelector('input');rg.oninput=()=>{row.querySelector('.val').textContent=dbText(Number(rg.value));};rg.onchange=()=>{setQuickVolume(key,Number(rg.value));};box.appendChild(row);}const lb=row.querySelector('label');lb.textContent=label;lb.title=found?(q.name||''):'Faixa não encontrada no projeto';const rg=row.querySelector('input');rg.disabled=!found;if(document.activeElement!==rg)rg.value=db;const val=row.querySelector('.val');val.className='val'+(found?'':' missing');val.textContent=found?dbText(db):'-';});}
function setQuickVolume(role,valueDb){writeConfig('/api/show/quick-volume',{role,valueDb}).then(()=>load(true)).catch(showRemoteError);}
function resetShowClock(){api('/api/show/clock-reset',{}).then(()=>load(true)).catch(showRemoteError);}
function remoteErrorMessage(e){
 if(e&&e.network)return e.aborted?'Tempo esgotado ao conectar ao MR18 DAW':'Sem conexão com o MR18 DAW';
 if(e&&e.status===409)return (e.payload&&e.payload.message)||'Estado alterado em outro dispositivo; recarregando o estado atual.';
 if(e&&e.status===429)return (e.payload&&e.payload.message)||'Limite de 10 instâncias simultâneas.';
 if(e&&e.status===410)return (e.payload&&e.payload.message)||'Modo Show foi fechado; recarregue a página.';
 if(e&&e.status===403)return 'Sem permissão para este Layout.';
 if(e&&e.status>=500)return 'Erro no servidor do Modo Show.';
 return 'Erro ao conectar';
}
function clearReconnectTimer(){if(reconnectTimer){clearTimeout(reconnectTimer);reconnectTimer=null;}}
function setStatusText(text){const el=document.getElementById('status');if(!el)return;if(text)el.hidden=false;el.textContent=text;}
function scheduleReconnect(){
 offline=true;reconnectAttempts++;
 setStatusText('Sem conexão — reconectando'+(reconnectAttempts>1?' (tentativa '+reconnectAttempts+')':'')+'…');
 clearReconnectTimer();
 const delay=Math.min(10000,500*Math.pow(2,Math.min(reconnectAttempts-1,5)));
 reconnectTimer=setTimeout(()=>{reconnectTimer=null;load(true);},delay);
}
function scheduleSessionReload(){
 if(reloadScheduled)return;reloadScheduled=true;
 const status=document.getElementById('status');
 setStatusText('Modo Show foi reaberto; recarregando…');
 let allow=true;
 try{const last=Number(sessionStorage.getItem('mr18ReloadAt')||0);if(Date.now()-last<5000)allow=false;sessionStorage.setItem('mr18ReloadAt',String(Date.now()));}catch(_){}
 if(allow)setTimeout(()=>{try{location.reload();}catch(_){}},1200);
 else setTimeout(()=>{reloadScheduled=false;load(true);},3000);
}
function showRemoteError(e){
 const msg=remoteErrorMessage(e);
 if(e&&e.network){scheduleReconnect();return;}
 setStatusText(msg);
 if(e&&e.status===410){scheduleSessionReload();return;}
 if(e&&e.status===409){
  conflictNotice=msg;setTimeout(()=>{conflictNotice='';},4000);
  clearReconnectTimer();reconnectTimer=setTimeout(()=>{reconnectTimer=null;load(true);},150);
  return;
 }
 const body=document.getElementById('monitorBody');if(body)body.textContent=msg;
}
async function api(path,data,opts){
 opts=opts||{};
 let reqPath=path+(path.includes('?')?'&':'?')+'instance='+encodeURIComponent(instanceId);
 reqPath+='&remoteSession='+encodeURIComponent(window.__REMOTE_SESSION__||'');
 const body=data===undefined?undefined:JSON.stringify(Object.assign({},data,{instance:instanceId,instanceId:instanceId,remoteSession:window.__REMOTE_SESSION__||''}));
 const ctrl=(typeof AbortController!=='undefined')?new AbortController():null;
 const timer=ctrl?setTimeout(()=>{try{ctrl.abort();}catch(_){}} ,opts.timeoutMs||REQUEST_TIMEOUT_MS):null;
 let r;
 try{
  r=await fetch(reqPath,{method:data===undefined?'GET':'POST',headers:{'Content-Type':'application/json'},body,cache:'no-store',signal:ctrl?ctrl.signal:undefined});
 }catch(err){
  if(timer)clearTimeout(timer);
  const e=new Error(err&&err.name==='AbortError'?'Tempo esgotado ao conectar ao MR18 DAW':'Sem conexão com o MR18 DAW');
  e.status=0;e.network=true;e.aborted=!!(err&&err.name==='AbortError');throw e;
 }
 if(timer)clearTimeout(timer);
 if(!r.ok){
  let payload=null;try{payload=await r.json();}catch(_){}
  const err=new Error((payload&&(payload.message||payload.error))||('HTTP '+r.status));
  err.status=r.status;err.payload=payload;throw err;
 }
 let out={};try{out=await r.json();}catch(_){out={};}
 if(out&&out.stateVersion!==undefined&&Number.isFinite(Number(out.stateVersion)))stateVersion=Number(out.stateVersion);
 return out;
}
function writeConfig(path,data){const p=Object.assign({},data);if(Number.isFinite(stateVersion)&&stateVersion>0)p.expectedVersion=stateVersion;return api(path,p);}
let loading=false;
async function load(force){
 if(loading)return;if(offline&&!force)return;
 loading=true;
 try{
  const st=await api('/api/show');
  if(st&&st.stateVersion!==undefined&&Number.isFinite(Number(st.stateVersion)))stateVersion=Number(st.stateVersion);
  const wasOffline=offline;offline=false;reconnectAttempts=0;clearReconnectTimer();
  regs=st.regions||[];order=st.order||regs.map((_,i)=>i);checked=st.checked||st.checkedRegions||[];nowReg=(st.nowPlayingRegion===undefined?-1:st.nowPlayingRegion);nextReg=(st.nextRegion===undefined?-1:st.nextRegion);remainingSec=(st.remainingSec===undefined?-1:st.remainingSec);nowName=st.nowPlayingName||'';nextName=st.nextRegionName||'';quickMix=st.quickMix||{};showElapsedSec=Number(st.showElapsedSec)||0;active=!!(st.playing||st.recording||st.remoteSequenceActive);consoleState=st.console||st.mixer||{};channels=st.channels||[];monitorState=st.monitor||{};busLocked=!!st.busSelected;canAccessShow=!!st.canAccessShow;screenMode=st.screenMode==='BOTH'||st.screenMode==='SHOW_ONLY'||st.screenMode==='MONITOR_ONLY'?st.screenMode:'MONITOR_ONLY';regionEndAction=Number.isInteger(st.regionEndAction)?Math.max(0,Math.min(3,st.regionEndAction)):0;document.getElementById('project').textContent=st.project||'';setStatusText(conflictNotice||(wasOffline?'Reconectado • ':'')+(st.playing?'Tocando':'Parado')+(st.recording?' • Gravando':'')+(st.remoteSequenceActive?' • Sequência':''));const nn=document.getElementById('nowNext');if(nowReg>=0){nn.classList.add('show');nn.innerHTML='';nn.appendChild(document.createTextNode('▶ Tocando agora: '+(nowName||('Região '+(nowReg+1)))+(remainingSec>=0?' — restam '+fmt(remainingSec):'')));if(nextReg>=0){const s=document.createElement('span');s.className='nxt';s.textContent='A seguir: '+(nextName||('Região '+(nextReg+1)));nn.appendChild(s);}else if(nowReg>=0){const s=document.createElement('span');s.className='nxt';s.textContent='Fim do setlist';nn.appendChild(s);}}else{nn.classList.remove('show');nn.innerHTML='';}if(!dragActive)render();renderShowClock();renderQuickMix();
 }catch(e){showRemoteError(e);}finally{loading=false;}
}
function sanitizePauseSeconds(v){return String(v==null?'':v).replace(/\D/g,'').slice(0,3);}
function pauseAfter(ri){const r=regs[ri];const n=Number(r&&r.pauseAfterSec!==undefined?r.pauseAfterSec:0);return isFinite(n)?Math.max(0,Math.min(999,Math.floor(n))):0;}
function regionDuration(ri){const r=regs[ri];return r?Math.max(0,(+r.duration||((+r.endSec||0)-(+r.startSec||0))||0)):0;}
function totalShowSec(){
 const selected=order.filter(ri=>regs[ri]);
 let total=selected.reduce((sum,ri)=>sum+regionDuration(ri),0);
 if(regionEndAction===2){
   for(let pos=0;pos<selected.length-1;pos++)total+=pauseAfter(selected[pos]);   // pausa entre faixas; não conta pausa final
   // `pauseAfterSec` também foi salvo por região; acima soma pausa de cada faixa antes da próxima.
 }
 return total;
}
function renderShow(){
 const list=document.getElementById('list');if(!list)return;list.innerHTML='';
 const allRegionIndices=regs.map((_,i)=>i);
 const displayed=organizing?allRegionIndices:order;
 if(!displayed.length){list.innerHTML='<li class=empty>'+(organizing?'Nenhuma região no projeto':'Nenhuma região na playlist')+'</li>';renderTotal();return;}
 displayed.forEach((ri,pos)=>{
   const r=regs[ri];if(!r)return;
   const inPlaylist=order.includes(ri);const playlistPos=order.indexOf(ri);
   const li=document.createElement('li');li.dataset.pos=String(organizing?pos:pos);li.dataset.ri=String(ri);li.draggable=!organizing;
   li.innerHTML='<div class=row><div class=swatch style="background:'+r.colourCss+'"></div><span class=num>'+((organizing?(inPlaylist?playlistPos+1:'•'):(pos+1))+'.')+'</span><div class=info><div class=name></div><div class=meta></div></div><span class=mark></span><div class=rowbtns><button class=primary type="button" onclick="playPos('+(organizing?playlistPos:pos)+')">Tocar</button><button class=rec type="button" onclick="recPos('+(organizing?playlistPos:pos)+')">Gravar</button></div></div>';
   li.querySelector('.name').textContent=r.name||('Região '+(ri+1));const isNow=(nowReg===ri),isNext=(nextReg===ri&&!isNow);if(isNow)li.classList.add('current');if(isNext)li.classList.add('next');if(inPlaylist)li.classList.add('playlist-selected');
   const nm=li.querySelector('.name');if(isNow){const b=document.createElement('span');b.className='badge now';b.textContent='▶ Tocando agora';nm.appendChild(b);}else if(isNext){const b=document.createElement('span');b.className='badge next';b.textContent='A seguir';nm.appendChild(b);}
   li.querySelector('.meta').textContent=isNow&&remainingSec>=0?('restam '+fmt(remainingSec)):fmt(regionDuration(ri));const marked=checked.includes(ri);if(marked){li.classList.add('checked');if(!organizing){li.querySelector('.mark').textContent='✓';li.querySelector('.mark').title='Executado do início ao fim sem interrupção';}}
   if(organizing){
      const toggle=document.createElement('input');toggle.type='checkbox';toggle.className='playlistToggle';toggle.checked=inPlaylist;toggle.title='Incluir na playlist';toggle.onclick=e=>{e.stopPropagation();toggleRegionPlaylist(ri);};li.querySelector('.mark').appendChild(toggle);
      // Botões de reprodução não são usados no modo seleção.
      li.querySelector('.rowbtns').style.display='none';
      li.addEventListener('click',e=>{if(e.target.closest&&(e.target.closest('.rowbtns')||e.target.closest('.playlistToggle')||e.target.closest('.pauseAfterInput')))return;toggleRegionPlaylist(ri);});
      if(regionEndAction===2){ // só quando `Avançar para próxima região`
        const pause=document.createElement('label');pause.className='pauseAfterLabel';pause.textContent='Pausa após (s) ';
        const input=document.createElement('input');input.type='text';input.className='pauseAfterInput';input.inputMode='numeric';input.pattern='[0-9]{0,3}';input.maxLength=3;input.placeholder='0';input.value=String(pauseAfter(ri));input.title='Segundos após esta região; máximo 3 dígitos';input.dataset.ri=String(ri);
        input.onclick=e=>e.stopPropagation();input.oninput=()=>{input.value=sanitizePauseSeconds(input.value);};input.onchange=()=>setRegionPause(ri,input.value);pause.appendChild(input);li.querySelector('.info').appendChild(pause);
      }
      // Drag reorder só fora de Organizar? Em Organizar, seleção; ordem preservada.
   }else{
      li.addEventListener('dragstart',onDragStart);li.addEventListener('dragover',onDragOver);li.addEventListener('drop',onDrop);li.addEventListener('dragend',onDragEnd);li.addEventListener('pointerdown',onPointerDown);li.addEventListener('pointermove',onPointerMove);li.addEventListener('pointerup',onPointerUp);li.addEventListener('pointercancel',onPointerUp);
   }
   list.appendChild(li);
 });
 renderTotal();
}
function renderTotal(){
 let el=document.getElementById('showTotal');if(!el)return;el.textContent='Tempo total do show: '+fmt(totalShowSec())+(regionEndAction===2?' (inclui pausas)':''); 
}
async function commitPlaylist(next){if(!canAccessShow)return;order=next.filter(ri=>regs[ri]);render();try{await writeConfig('/api/show/order',{order});}catch(e){showRemoteError(e);}finally{await load(true);}}
async function toggleRegionPlaylist(ri){if(!canAccessShow)return;const next=order.slice();const at=next.indexOf(ri);if(at>=0)next.splice(at,1);else next.push(ri);await commitPlaylist(next);}
async function setRegionPause(ri,value){if(!canAccessShow)return;const sec=Math.max(0,Math.min(999,Number(sanitizePauseSeconds(value))||0));if(regs[ri])regs[ri].pauseAfterSec=sec;render();try{await writeConfig('/api/show/region-pause',{index:ri,regionIndex:ri,regionId:regs[ri]?regs[ri].id:null,pauseAfterSec:sec,seconds:sec});}catch(e){showRemoteError(e);}finally{await load(true);}}
async function setRegionEndAction(action){if(!canAccessShow)return;action=Number(action);if(!Number.isInteger(action)||action<0||action>3)action=0;regionEndAction=action;render();try{await writeConfig('/api/show/region-end-action',{action,value:action,regionEndAction:action});}catch(e){showRemoteError(e);}finally{await load(true);}}

function render(){renderMode();renderConsoleAndChannels();if(screenMode!=='MONITOR_ONLY')renderShow();if(screenMode!=='SHOW_ONLY')renderMonitor();}
function renderMode(){
 const layout=document.getElementById('layout');
 if(!layout)return;
 const mode=screenMode==='BOTH'?'mode-both':screenMode==='SHOW_ONLY'?'mode-show-only':'mode-monitor-only';
 layout.className=mode;
 const select=document.getElementById('screenMode');if(select)select.value=screenMode;
 const busField=document.getElementById('modeBarBus');if(busField)busField.hidden=busLocked;
 const layoutField=document.getElementById('modeBarLayout');if(layoutField)layoutField.hidden=!(busLocked && canAccessShow);
 const organizeButton=document.getElementById('organizeButton');if(organizeButton)organizeButton.hidden=!canAccessShow;
 const regionEndSelect=document.getElementById('regionEndAction');if(regionEndSelect)regionEndSelect.value=String(regionEndAction);
}
function renderConsoleAndChannels(){
 const name=consoleState.renderedName||consoleState.name||consoleState.consoleName||consoleState.mixerName||'Console na rede';
 const model=consoleState.model||'';
 const ip=consoleState.ip||'';
 const connected=!!consoleState.connected;
 const consoleBox=document.getElementById('monitorConsole');if(consoleBox)consoleBox.textContent=connected?(name+(model?' • '+model:'')+(ip?' • '+ip:'')):'Procurando console na rede...';
 const info=document.getElementById('consoleInfo');if(info)info.textContent=(connected?'Conectado: ':'Procurando console na rede... ')+name+(model?' • '+model:'')+(ip?' • '+ip:'');
 const select=document.getElementById('monitorChannel');
 if(select){
   const current=select.value||String(monitorSelection.channelId||monitorSelection.channel||1);
   select.innerHTML='';
   if(!channels.length){const o=document.createElement('option');o.value='1';o.textContent='Canal 1';select.appendChild(o);}
   channels.forEach(c=>{const o=document.createElement('option');o.value=String(c.channelId||((c.id||0)+1));o.textContent=c.renderedName||c.name||('Canal '+(c.channelId||((c.id||0)+1)));if(c.customName)o.title=c.customName;select.appendChild(o);});
   select.value=current;if(!select.value&&channels.length)select.value=String(channels[0].channelId||1);
 }
 renderBusOptions(document.getElementById('monitorBus'));
 renderPicked();
}
function renderBusOptions(select){
 if(!select)return;
 const busOptions=Array.isArray(monitorState.busOptions)?monitorState.busOptions:
   (Array.isArray(monitorState.buses)?monitorState.buses:[]);
 const existing=select.value||'';
 const list=busOptions.length?busOptions:[
   {id:1,name:'Bus 1'},{id:2,name:'Bus 2'},{id:3,name:'Bus 3'},
   {id:4,name:'Bus 4'},{id:5,name:'Bus 5'},{id:6,name:'Bus 6'},
   {id:7,name:'FXSnd1'},{id:8,name:'FXSnd2'}
 ];
 const valueOf=(bus,i)=>String(bus.id!==undefined?bus.id:bus.index!==undefined?bus.index:i+1);
 const nameOf=(bus,i)=>bus.renderedName||bus.name||bus.label||('Bus '+(i+1));
 const renderedList=list.slice();
 if(!busLocked)renderedList.unshift({id:'',name:'Escolha o In Ear'});   // padrão vazio; Bus1..Bus8/FXSnd livres
 const optionsKey=renderedList.map((bus,i)=>valueOf(bus,i)+'='+nameOf(bus,i)).join('|');
 if(select.dataset.optionsKey!==optionsKey){
   select.innerHTML='';
   renderedList.forEach((bus,i)=>{const o=document.createElement('option');o.value=valueOf(bus,i);o.textContent=nameOf(bus,i);if(bus.customName)o.title=bus.customName;select.appendChild(o);});
   select.dataset.optionsKey=optionsKey;
 }
 const serverSelected = monitorState.selectedBus || monitorState.busId || monitorState.outputId;
 const savedSelected = monitorSelection.outputId || monitorSelection.busId;
 let desired;
 if(busLocked){
   desired=serverSelected || savedSelected || existing || (list[0]?valueOf(list[0],0):'1');
 }else{
   // `existing` vazio = nenhum Bus; não injetar Bus1 nem valor salvo. Bus1 pode ser escolhido normalmente.
   desired = existing==='' ? '' : (existing || serverSelected || (list[0]?valueOf(list[0],0):'1'));
 }
 const nextValue=String(desired);
 if(select.value!==nextValue)select.value=nextValue;
 if(!select.value&&select.options.length)select.selectedIndex=0;   // primeira opção = Escolha o In Ear, não Bus1
}

function renderPicked(){
 const picked=document.getElementById('monitorPicked');if(!picked)return;
 if(!busLocked){picked.textContent='Monitor';return;}
 let outText=monitorState.name||'';
 if(!outText){
   const busSel=document.getElementById('monitorBus');
   outText=busSel&&busSel.value?busSel.options[busSel.selectedIndex].textContent:'';
 }
 if(!outText){const selected=monitorState.selectedBus||monitorState.busId||monitorState.outputId;if(selected)outText='Bus '+selected;}
 picked.textContent='Monitor'+(outText?' • Bus: '+outText:'');
}
function fmtDb(v){v=Number(v);if(!isFinite(v)||v<=0.0001)return '-inf';const db=20*Math.log10(v);return (db>=0?'+':'')+db.toFixed(1)+' dB';}
function fmtXAirDb(v){
 v=Number(v);if(!isFinite(v)||v<=0.000001)return '-inf';if(v>=1)return '+10.0 dB';
 let db;
 if(v<0.0625)db=(v-0.1875)/0.00208333333;
 else if(v<0.25)db=(v-0.4375)/0.00625;
 else if(v<0.5)db=(v-0.625)/0.0125;
 else db=(v-0.75)/0.025;
 db=Math.max(-90,Math.min(10,db));return (db>=0?'+':'')+db.toFixed(1)+' dB';
}
function renderMonitor(){
 renderPicked();
 const body=document.getElementById('monitorBody');if(!body)return;
 const available=!!monitorState.available;
 const wired=monitorState.hardwareWired!==false;
 body.textContent=available
   ?(wired
     ?''
     :(monitorState.reason||'Seleção ativa. Envio real para a console ainda não ligado (OSC/roteamento não verificado).'))
   :(monitorState.reason||'Controles de faders pessoais precisam `AUX`, `send`, `output`, `routing`, `OSC` verificados no hardware.');

 // Seleção de Bus fica no Personal monitoring, acima do volume do bus.
 const busSelect=document.getElementById('monitorBus');
 if(busSelect){
   renderBusOptions(busSelect);
   busSelect.disabled=!available;
 }

 const busVolume=Number(monitorState.busVolume!==undefined?monitorState.busVolume:monitorState.overallVolume!==undefined?monitorState.overallVolume:monitorState.volume!==undefined?monitorState.volume:1);
 const volumeInput=document.getElementById('monitorBusVolume');
 if(volumeInput&&!volumeInput.matches(':active')){volumeInput.value=String(isFinite(busVolume)?Math.max(0,Math.min(1,busVolume)):1);}
 if(volumeInput)volumeInput.disabled=!available;
 const volumeText=document.getElementById('monitorBusVolumeText');if(volumeText)volumeText.textContent=fmtXAirDb(isFinite(busVolume)?busVolume:1);

 const container=document.getElementById('monitorChannels');if(!container)return;
 const sourceChannels=Array.isArray(monitorState.channels)?monitorState.channels:
   (Array.isArray(monitorState.sources)?monitorState.sources:channels);
 if(!sourceChannels.length){
   if(container.dataset.monitorKey!=='empty'){container.innerHTML='<div class=empty>Nenhum canal recebido</div>';container.dataset.monitorKey='empty';}
   return;
 }
 const strips=sourceChannels.map((c,i)=>{
   const id=c.channelId!==undefined?c.channelId:c.id!==undefined?(Number(c.id)+1):(i+1);
   const sourceId=c.sourceId!==undefined?c.sourceId:c.channelId!==undefined?c.channelId-1:c.id!==undefined?c.id:i;
   const name=c.renderedName||c.name||c.customName||('Canal '+id);
   const value=Number(c.level!==undefined?c.level:c.value!==undefined?c.value:c.sendLevel!==undefined?c.sendLevel:c.fader!==undefined?c.fader:0);
   const safeValue=isFinite(value)?Math.max(0,Math.min(1,value)):0;
   return {sourceId,name,safeValue,customName:c.customName||''};
 });
 const key=strips.map(x=>String(x.sourceId)).join(',');
 if(container.dataset.monitorKey!==key || !container.querySelector('.monitorChannelStrip')){
   container.innerHTML='';
   strips.forEach((x,i)=>{
     const sid=x.sourceId;
     const strip=document.createElement('div');strip.className='monitorChannelStrip';strip.dataset.channel=String(sid);
     const nameDiv=document.createElement('div');nameDiv.className='monitorChannelName';nameDiv.textContent=x.name;if(x.customName)nameDiv.title=x.customName;

     const wrap=document.createElement('div');wrap.className='monitorFaderWrap';
     const slider=document.createElement('input');slider.className='monitorFader';slider.type='range';slider.min='0';slider.max='1';slider.step='0.001';slider.value=String(x.safeValue);slider.disabled=!available;
     slider.orient='vertical';slider.dataset.channel=String(sid);
     const onDown=()=>{monitorFaderActive=true;};
     const onUp=()=>{monitorFaderActive=false;};
     slider.addEventListener('pointerdown',onDown);slider.addEventListener('mousedown',onDown);slider.addEventListener('touchstart',onDown,{passive:true});
     slider.addEventListener('pointerup',onUp);slider.addEventListener('pointercancel',onUp);slider.addEventListener('mouseup',onUp);slider.addEventListener('touchend',onUp);slider.addEventListener('change',onUp);slider.addEventListener('blur',onUp);
     wrap.appendChild(slider);

     const val=document.createElement('span');val.className='monitorChannelValue';val.textContent=fmtXAirDb(x.safeValue);
     slider.oninput=()=>{val.textContent=fmtXAirDb(+slider.value);setMonitorChannelLevel(sid,+slider.value);};
     strip.appendChild(nameDiv);strip.appendChild(wrap);strip.appendChild(val);container.appendChild(strip);
   });
   container.dataset.monitorKey=key;
 }
 strips.forEach((x,i)=>{
   const strip=container.querySelector('.monitorChannelStrip[data-channel="'+String(x.sourceId).replace(/"/g,'')+'"]') || container.children[i];if(!strip)return;
   const nameDiv=strip.querySelector('.monitorChannelName');if(nameDiv&&nameDiv.textContent!==x.name)nameDiv.textContent=x.name;
   const slider=strip.querySelector('.monitorFader');const val=strip.querySelector('.monitorChannelValue');
   if(slider){
     slider.disabled=!available;
     const userEditing=monitorFaderActive || slider.matches(':active') || document.activeElement===slider;
     if(!userEditing){
       const next=String(x.safeValue);if(slider.value!==next)slider.value=next;
       if(val)val.textContent=fmtXAirDb(x.safeValue);
     }
   }
 });
}
function setMonitorBus(id){if(busLocked || id==='' || id===null || id===undefined)return;monitorState.busId=id;monitorState.selectedBus=id;monitorState.outputId=id;monitorSelection.outputId=String(id);monitorSelection.busId=String(id);renderMonitor();api('/api/monitor/bus',{bus:id,busId:id,outputId:id}).then(()=>{busLocked=true;renderMode();return load();}).catch(showRemoteError);}
function setMonitorBusVolume(value){value=Math.max(0,Math.min(1,+value||0));monitorState.busVolume=value;const t=document.getElementById('monitorBusVolumeText');if(t)t.textContent=fmtXAirDb(value);const bus=monitorState.selectedBus||monitorState.busId||monitorState.outputId||'';api('/api/monitor/volume',{value,volume:value,level:value,bus,busId:bus,outputId:bus}).then(()=>load()).catch(showRemoteError);}
function setMonitorChannelLevel(channel,value){
 value=Math.max(0,Math.min(1,+value||0));
 const key=String(channel);
 if(monitorSendTimers[key])clearTimeout(monitorSendTimers[key]);
 monitorSendTimers[key]=setTimeout(()=>{
   const bus=monitorState.selectedBus||monitorState.busId||monitorState.outputId||'';
   api('/api/monitor/level',{channel,index:channel,source:channel,sourceId:channel,value,level:value,bus,busId:bus}).catch(showRemoteError);
   delete monitorSendTimers[key];
 },35);
}
function setScreenMode(mode){if(!busLocked)return;if(mode!=='BOTH'&&mode!=='SHOW_ONLY'&&mode!=='MONITOR_ONLY')mode='MONITOR_ONLY';if((mode==='BOTH'||mode==='SHOW_ONLY')&&!canAccessShow)mode='MONITOR_ONLY';screenMode=mode;renderMode();writeConfig('/api/screen-mode',{mode:screenMode,screenMode}).then(()=>load(true)).catch(showRemoteError);}
function toggleOrganize(ev){if(ev){ev.preventDefault();ev.stopPropagation();}if(!canAccessShow){organizing=false;renderMode();return;}organizing=!organizing;dragActive=false;ptrDrag=null;document.body.classList.toggle('organizing',organizing);const b=document.getElementById('organizeButton');if(b){b.classList.toggle('organizing',organizing);b.setAttribute('aria-pressed',organizing?'true':'false');b.style.opacity=organizing?'0.55':'1';b.textContent=organizing?'Organizar (ligado)':'Organizar';}render();}
function onDragStart(e){dragActive=true;dragPos=+this.dataset.pos;e.dataTransfer.setData('text/plain',String(dragPos));e.dataTransfer.effectAllowed='move';}
function onDragOver(e){if(!organizing)return;e.preventDefault();e.dataTransfer.dropEffect='move';this.classList.add('dropTarget');}
function onDragEnd(){dragActive=false;dragPos=null;document.querySelectorAll('.dropTarget').forEach(x=>x.classList.remove('dropTarget'));}
function onPointerDown(e){if(!organizing||e.pointerType==='mouse')return;const li=e.currentTarget;dragActive=true;ptrDrag={li:li,id:e.pointerId,y:e.clientY,moved:false};try{li.setPointerCapture(e.pointerId);}catch(_){}e.preventDefault();}
function onPointerMove(e){if(!ptrDrag||e.pointerId!==ptrDrag.id)return;if(!ptrDrag.moved&&Math.abs(e.clientY-ptrDrag.y)<8)return;ptrDrag.moved=true;const el=document.elementFromPoint(e.clientX,e.clientY);const t=el&&el.closest('li');document.querySelectorAll('li.dropTarget').forEach(x=>x.classList.remove('dropTarget'));if(t&&t!==ptrDrag.li)t.classList.add('dropTarget');e.preventDefault();}
function onPointerUp(e){if(!ptrDrag||e.pointerId!==ptrDrag.id)return;const li=ptrDrag.li,from=+li.dataset.pos,moved=ptrDrag.moved;const el=document.elementFromPoint(e.clientX,e.clientY);const t=el&&el.closest('li');const to=t?+t.dataset.pos:from;ptrDrag=null;dragActive=false;try{li.releasePointerCapture(e.pointerId);}catch(_){}document.querySelectorAll('li.dropTarget').forEach(x=>x.classList.remove('dropTarget'));if(moved&&Number.isFinite(from)&&Number.isFinite(to)&&to!==from)commitOrder(from,to);else render();}
async function commitOrder(from,to){const [x]=order.splice(from,1);order.splice(to,0,x);render();try{await writeConfig('/api/show/order',{order});}catch(e){showRemoteError(e);}finally{await load(true);}}
async function onDrop(e){if(!organizing)return;e.preventDefault();e.stopPropagation();const from=dragPos??+e.dataTransfer.getData('text/plain');const to=+this.dataset.pos;onDragEnd();if(!Number.isFinite(from)||!Number.isFinite(to)||from===to){render();return;}commitOrder(from,to);}
async function stopAll(){active=false;await api('/api/show/stop',{});await load();}
async function playPos(pos){if(active){await stopAll();return;}selected=pos;const ri=order[pos];if(ri===undefined)return;active=true;await api('/api/show/play',{index:ri});}
async function recPos(pos){if(active){await stopAll();return;}selected=pos;const ri=order[pos];if(ri===undefined)return;active=true;await api('/api/show/record',{index:ri});}
async function act(kind){if(active||kind==='stop'){await stopAll();return;}if(kind==='play'){active=true;await api('/api/show/play-all',{});}else if(kind==='record'){active=true;await api('/api/show/record-all',{});}}
// Um clique em Tocar/Gravar inicia; o próximo clique em QUALQUER parte para.
// (#panicRow é excluído: o pânico tem fluxo próprio de confirmação.)
document.body.addEventListener('click',async e=>{if(!active||organizing)return;if(e.target&&e.target.closest&&(e.target.closest('#onboarding')||e.target.closest('#modeBar')||e.target.closest('#panicRow')))return;e.preventDefault();e.stopPropagation();await stopAll();},true);
function leaveRemoteInstance(){try{const url='/api/leave?instance='+encodeURIComponent(instanceId)+'&remoteSession='+encodeURIComponent(window.__REMOTE_SESSION__||'');if(navigator.sendBeacon){navigator.sendBeacon(url);}else{fetch(url,{method:'POST',keepalive:true}).catch(()=>{});}}catch(e){}}
window.addEventListener('pagehide',leaveRemoteInstance);
// --- Kit de palco: PÂNICO (2 toques) + Wake Lock ---
let panicArmedUntil=0,panicTimer=null;
function setPanicLabel(text,armed){const btn=document.getElementById('panic');if(!btn)return;btn.textContent=text;btn.classList.toggle('armed',!!armed);}
async function panicTap(){
 const now=Date.now();
 if(now>panicArmedUntil){
  panicArmedUntil=now+3000;
  setPanicLabel('CONFIRMAR PÂNICO?',true);
  clearTimeout(panicTimer);
  panicTimer=setTimeout(()=>{panicArmedUntil=0;setPanicLabel('PÂNICO — Parar tudo',false);},3000);
  return;
 }
 panicArmedUntil=0;clearTimeout(panicTimer);
 setPanicLabel('PÂNICO acionado…',false);
 active=false;
 try{await api('/api/show/panic',{});}catch(e){setPanicLabel('PÂNICO — Parar tudo',false);showRemoteError(e);return;}
 const st=document.getElementById('status');if(st)st.textContent='PÂNICO: show parado e bypass geral ligado (sinal seco).';
 await load();
}
let wakeLockSentinel=null;
function setWakeDot(on){const d=document.getElementById('wakeDot');if(d)d.className=on?'on':'';}
async function acquireWakeLock(){
 if(!('wakeLock' in navigator)){setWakeDot(false);return;}
 try{
  wakeLockSentinel=await navigator.wakeLock.request('screen');
  wakeLockSentinel.addEventListener('release',()=>{wakeLockSentinel=null;setWakeDot(false);});
  setWakeDot(true);
 }catch(e){setWakeDot(false);}
}
document.addEventListener('visibilitychange',()=>{if(document.visibilityState==='visible'){acquireWakeLock();if(offline)load(true);}});
window.addEventListener('online',()=>{offline=false;reconnectAttempts=0;clearReconnectTimer();load(true);});
window.addEventListener('offline',()=>{offline=true;setStatusText('Sem conexão — aguardando rede…');});
renderMode();load();setInterval(()=>{if(!offline)load();},1000);acquireWakeLock();
</script>
</body>
</html>")HTML");
    }
};
