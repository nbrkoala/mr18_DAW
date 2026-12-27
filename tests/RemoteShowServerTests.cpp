// Testes do servidor remoto do Modo Show (/show): controle de versão das
// escritas de configuração (409 Conflict sem executar o callback), bump de
// versão só quando a escrita é aceita (validação 400 não incrementa), ETag /
// stateVersion no GET, reinício do servidor (410 reload_required para página
// antiga) e presença do JS de reconexão automática na página mobile.
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include "RemoteShowServer.h"

#include <atomic>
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

struct HttpResponse
{
    int status = 0;
    juce::String raw;
    juce::String body;
};

static bool httpRequest (int port, const juce::String& method, const juce::String& path,
                         const juce::String& body, HttpResponse& out)
{
    juce::StreamingSocket sock;

    if (! sock.connect ("127.0.0.1", port, 3000))
        return false;

    juce::String req;
    req << method << " " << path << " HTTP/1.1\r\n";
    req << "Host: 127.0.0.1\r\n";
    req << "Connection: close\r\n";

    if (method == "POST")
    {
        req << "Content-Type: application/json\r\n";
        req << "Content-Length: " << body.getNumBytesAsUTF8() << "\r\n";
        req << "\r\n";
        req << body;
    }
    else
    {
        req << "\r\n";
    }

    const char* raw = req.toRawUTF8();
    const int len = (int) req.getNumBytesAsUTF8();
    int written = 0;

    while (written < len)
    {
        const int n = sock.write (raw + written, len - written);
        if (n <= 0)
            break;
        written += n;
    }

    char buf[4096];
    juce::String resp;

    for (;;)
    {
        if (sock.waitUntilReady (true, 3000) <= 0)
            break;

        const int n = sock.read (buf, (int) sizeof (buf) - 1, false);

        if (n <= 0)
            break;

        buf[n] = 0;
        resp += juce::String::fromUTF8 (buf, n);
    }

    if (resp.isEmpty())
        return false;

    const int headerEnd = resp.indexOf ("\r\n\r\n");
    const juce::String statusLine = resp.upToFirstOccurrenceOf ("\r\n", false, false);
    const juce::String rest = statusLine.fromFirstOccurrenceOf (" ", false, false);
    out.status = rest.upToFirstOccurrenceOf (" ", false, false).trim().getIntValue();
    out.raw = resp;
    out.body = headerEnd >= 0 ? resp.substring (headerEnd + 4) : juce::String();
    return out.status > 0;
}

static juce::String apiPath (const juce::String& path, const juce::String& token)
{
    return path + (path.contains ("?") ? "&" : "?") + "remoteSession=" + token;
}

int main()
{
    std::atomic<int> orderCalls { 0 };
    std::atomic<int> pauseCalls { 0 };
    std::vector<int> lastOrder;

    RemoteShowServer::Callbacks cb;
    cb.getState = [] (const juce::String&) -> juce::var
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("project", "Teste Remoto");
        o->setProperty ("regions", juce::Array<juce::var>());
        o->setProperty ("stateVersion", 999);   // o servidor sobrescreve com a versão real
        return juce::var (o);
    };
    cb.canAccessShow = [] (const juce::String&) { return true; };
    cb.setOrder = [&] (const std::vector<int>& order)
    {
        lastOrder = order;
        orderCalls.fetch_add (1);
    };
    cb.setRegionPause = [&] (int, int) { pauseCalls.fetch_add (1); };
    cb.setScreenMode = [] (const juce::String&, const juce::String&) { return true; };

    RemoteShowServer server (cb);
    check (server.start (0, "127.0.0.1"), "servidor inicia em porta efemera");
    const int port = server.getPort();
    check (port > 0, "porta efemera atribuida");

    if (port <= 0)
    {
        std::cerr << "RemoteShowServerTests: nao conseguiu abrir porta" << std::endl;
        return 1;
    }

    const juce::String token = server.getSessionToken();
    check (token.isNotEmpty(), "token de sessao gerado");

    // ---- Página mobile: reconexão automática + conflito ----------------------
    {
        HttpResponse r;
        check (httpRequest (port, "GET", "/show", {}, r) && r.status == 200, "GET /show responde 200");
        check (r.body.contains ("AbortController"), "pagina usa AbortController (timeout)");
        check (r.body.contains ("reconnectAttempts"), "pagina tem backoff de reconexao");
        check (r.body.contains ("addEventListener('online'"), "pagina reage ao evento online");
        check (r.body.contains ("location.reload"), "pagina recarrega sozinha em 410");
        check (r.body.contains ("expectedVersion"), "pagina envia expectedVersion nas escritas");
        check (r.body.contains ("stateVersion"), "pagina acompanha stateVersion do estado");
        check (r.body.contains ("writeConfig"), "escritas de configuracao passam por writeConfig");
        check (r.body.contains ("e.status===409"), "pagina trata 409 (conflito de escrita)");
        check (r.body.contains ("__REMOTE_SESSION_VALUE__") == false, "token injetado na pagina");
        check (r.body.contains (token), "pagina contem o token da sessao");
    }

    // ---- GET /api/show: stateVersion real + ETag + no-store ------------------
    {
        HttpResponse r;
        check (httpRequest (port, "GET", apiPath ("/api/show", token), {}, r) && r.status == 200,
               "GET /api/show responde 200");
        const auto parsed = juce::JSON::parse (r.body);
        const auto version = parsed.isObject() ? parsed.getProperty ("stateVersion", juce::var()) : juce::var();
        check ((juce::int64) version == 1, "GET traz stateVersion=1");
        check ((juce::int64) version != 999, "servidor sobrescreve stateVersion do estado");
        check (r.raw.contains ("ETag: \"1\""), "GET traz ETag com a versao");
        check (r.raw.contains ("Cache-Control: no-store"), "GET nao e cacheavel");
        check (r.raw.contains ("HTTP/1.1 200 OK"), "status line 200");
    }

    const juce::String orderPath = apiPath ("/api/show/order", token);

    // ---- Primeira escrita com versão atual: aceita e incrementa --------------
    {
        HttpResponse r;
        check (httpRequest (port, "POST", orderPath, "{\"order\":[0,2],\"expectedVersion\":1}", r)
                   && r.status == 200, "POST order com versao atual = 200");
        check (r.body.contains ("\"stateVersion\":2"), "resposta da escrita ja traz a versao nova");
        check (orderCalls.load() == 1, "callback setOrder executado uma vez");
        check (lastOrder.size() == 2 && lastOrder[0] == 0 && lastOrder[1] == 2, "ordem recebida");
        check (server.getStateVersion() == 2, "versao do servidor = 2");
    }

    // ---- Conflito: versão antiga -> 409 e callback NÃO roda ------------------
    {
        HttpResponse r;
        check (httpRequest (port, "POST", orderPath, "{\"order\":[1],\"expectedVersion\":1}", r)
                   && r.status == 409, "POST com versao antiga = 409 Conflict");
        check (r.raw.contains ("HTTP/1.1 409 Conflict"), "status line 409");
        check (r.body.contains ("\"error\":\"version_conflict\""), "corpo do conflito identifica version_conflict");
        check (r.body.contains ("\"stateVersion\":2"), "corpo do conflito traz a versao atual");
        check (r.raw.contains ("ETag: \"2\""), "409 traz ETag atual");
        check (orderCalls.load() == 1, "conflito bloqueia a escrita (callback nao roda)");
        check (server.getStateVersion() == 2, "conflito nao incrementa a versao");
    }

    // ---- Versão inválida (não numérica) também é conflito --------------------
    {
        HttpResponse r;
        check (httpRequest (port, "POST", orderPath, "{\"order\":[1],\"expectedVersion\":\"abc\"}", r)
                   && r.status == 409, "expectedVersion invalido = 409");
        check (orderCalls.load() == 1, "expectedVersion invalido nao executa callback");
    }

    // ---- baseVersion como alias + escrita sem versão (compat) ---------------
    {
        HttpResponse r;
        check (httpRequest (port, "POST", orderPath, "{\"order\":[1,0],\"baseVersion\":2}", r)
                   && r.status == 200, "baseVersion=2 aceito e incrementa");
        check (r.body.contains ("\"stateVersion\":3"), "versao vira 3");
        check (orderCalls.load() == 2, "callback executado com baseVersion");

        check (httpRequest (port, "POST", orderPath, "{\"order\":[0]}", r) && r.status == 200,
               "POST antigo sem versao continua aceito");
        check (r.body.contains ("\"stateVersion\":4"), "versao vira 4");
        check (orderCalls.load() == 3, "callback executado sem versao");
    }

    // ---- Validação 400 não pode incrementar a versão -------------------------
    {
        HttpResponse r;
        check (httpRequest (port, "POST", apiPath ("/api/show/region-pause", token),
                            "{\"expectedVersion\":4}", r) && r.status == 400,
               "region-pause sem indice = 400");
        check (pauseCalls.load() == 0, "validacao falha nao chama callback");
        check (server.getStateVersion() == 4, "400 desfaz o incremento de versao");
    }

    // ---- Conflito com endpoint de pausa: callback não roda -------------------
    {
        const juce::String pausePath = apiPath ("/api/show/region-pause", token);
        HttpResponse r;
        check (httpRequest (port, "POST", pausePath,
                            "{\"index\":0,\"pauseAfterSec\":5,\"expectedVersion\":1}", r)
                   && r.status == 409, "region-pause com versao antiga = 409");
        check (pauseCalls.load() == 0, "conflito em region-pause nao chama callback");

        check (httpRequest (port, "POST", pausePath,
                            "{\"index\":0,\"pauseAfterSec\":5,\"expectedVersion\":4}", r)
                   && r.status == 200, "region-pause com versao atual = 200");
        check (pauseCalls.load() == 1, "region-pause valido chama callback");
        check (r.body.contains ("\"stateVersion\":5"), "versao vira 5");
    }

    // ---- Modo transporte (play/stop) não entra no controle de versão ---------
    {
        std::atomic<int> stops { 0 };
        // Reaproveita o servidor: só confere que POST sem versão não conflita.
        HttpResponse r;
        check (httpRequest (port, "POST", apiPath ("/api/show/stop", token), "{}", r)
                   && r.status == 200, "stop continua prioritario (sem conflito)");
        (void) stops;
    }

    // ---- Reinício: sessão antiga -> 410 reload_required; nova começa em 1 ----
    {
        check (server.start (0, "127.0.0.1"), "servidor reinicia em nova porta efemera");
        const int newPort = server.getPort();
        const juce::String newToken = server.getSessionToken();

        check (newPort > 0, "nova porta efemera atribuida");
        check (newToken.isNotEmpty() && newToken != token, "token muda ao reiniciar");
        check (server.getStateVersion() == 1, "versao recomeca em 1");

        HttpResponse r;
        check (httpRequest (newPort, "POST", apiPath ("/api/show/order", token),
                            "{\"order\":[0]}", r) && r.status == 410,
               "pagina antiga recebe 410 Gone");
        check (r.body.contains ("reload_required"), "410 pede reload da pagina");
        check (orderCalls.load() == 3, "pagina antiga nao executa escrita");

        HttpResponse fresh;
        check (httpRequest (newPort, "GET", apiPath ("/api/show", newToken), {}, fresh)
                   && fresh.status == 200, "nova sessao le o estado");
        const auto freshParsed = juce::JSON::parse (fresh.body);
        check (freshParsed.isObject() && (juce::int64) freshParsed.getProperty ("stateVersion", juce::var()) == 1,
               "nova sessao comeca na versao 1");
    }

    server.stop();
    server.stop();   // idempotente

    if (failures == 0)
        std::cout << "RemoteShowServerTests: OK" << std::endl;
    else
        std::cerr << "RemoteShowServerTests: " << failures << " falha(s)" << std::endl;

    return failures == 0 ? 0 : 1;
}
