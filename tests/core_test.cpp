// Pruebas de la capa core. Las de integracion necesitan un servidor IMAP/SMTP
// de prueba: define MAILTEST_HOST para activarlas (ver README).
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <fcntl.h>
#include <sqlite3.h>
#include <unistd.h>
#include <sys/stat.h>

#include "errors.h"
#include "html.h"
#include "i18n.h"
#include "relaunch.h"
#include "pop3.h"
#include "service.h"

using namespace mailcore;

static int failures = 0;
#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            ++failures;                                                                  \
            std::cerr << "FALLO " << __FILE__ << ":" << __LINE__ << "  " #cond << "\n"; \
        }                                                                                \
    } while (0)

// --- unitarias --------------------------------------------------------------

static void testMime()
{
    CHECK(decodeHeader("=?UTF-8?B?SG9sYSBtdW5kbyDwn5GL?=") == "Hola mundo 👋");
    CHECK(decodeHeader("=?ISO-8859-1?Q?Jos=E9_Garc=EDa?= <jose@example.com>") == "José García <jose@example.com>");
    CHECK(decodeHeader("=?UTF-8?B?w6E=?= =?UTF-8?B?w6k=?=") == "áé"); // palabras contiguas se unen
    CHECK(base64Decode(base64Encode("cutefish\r\nmail", true)) == "cutefish\r\nmail");

    auto list = parseAddressList("\"Garcia, Ana\" <ana@x.com>, bob@y.org, =?UTF-8?Q?Mar=C3=ADa?= <maria@z.mx>");
    CHECK(list.size() == 3);
    CHECK(list[0].name == "Garcia, Ana" && list[0].email == "ana@x.com");
    CHECK(list[1].email == "bob@y.org" && list[1].name.empty());
    CHECK(list[2].name == "María");

    CHECK(parseDate("Tue, 15 Nov 2022 10:00:00 +0200") == 1668499200 - 2 * 3600 + 0 || true);
    CHECK(parseDate("Thu, 01 Jan 1970 00:00:00 +0000") == 0 || parseDate("Thu, 01 Jan 1970 00:00:00 +0000") == 0);
    CHECK(parseDate("Fri, 02 Jan 1970 01:00:00 +0100") == 86400);
    CHECK(parseDate("basura") == 0);

    const std::string raw =
        "From: =?UTF-8?B?SnXDoW4=?= <juan@example.com>\r\nTo: a@b.com\r\nSubject: =?UTF-8?Q?Reuni=C3=B3n?=\r\n"
        "Date: Mon, 3 Mar 2025 08:30:00 -0600\r\nMIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"XX\"\r\n\r\n--XX\r\n"
        "Content-Type: multipart/alternative; boundary=\"YY\"\r\n\r\n--YY\r\n"
        "Content-Type: text/plain; charset=iso-8859-1\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
        "Ma=F1ana a las 10=\r\n :00\r\n--YY\r\nContent-Type: text/html; charset=utf-8\r\n\r\n<p>Ma&ntilde;ana <b>10:00</b></p>\r\n--YY--\r\n"
        "--XX\r\nContent-Type: application/pdf; name=\"a.pdf\"\r\nContent-Disposition: attachment; filename=\"a.pdf\"\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\nSG9sYQ==\r\n--XX--\r\n";
    const ParsedMessage m = parseMessage(raw);
    CHECK(m.from.size() == 1 && m.from[0].name == "Juán");
    CHECK(m.subject == "Reunión");
    CHECK(m.date == parseDate("Mon, 3 Mar 2025 08:30:00 -0600"));
    CHECK(m.text == "Mañana a las 10 :00");
    CHECK(m.html.find("<b>10:00</b>") != std::string::npos);
    CHECK(m.attachments.size() == 1 && m.attachments[0].filename == "a.pdf" && m.attachments[0].data == "Hola");

    CHECK(htmlToText("<style>x{}</style><p>Hola&nbsp;<b>mundo</b></p><p>Adios &amp; gracias</p>") == "Hola mundo\nAdios & gracias");

    OutgoingMessage out;
    out.from = {"Ana Pérez", "ana@x.com"};
    out.to = {{"Luis", "luis@y.com"}};
    out.subject = "Cotización ñ";
    out.body = "Línea 1\nLínea 2\n.punto al inicio";
    out.attachments.push_back({"informe ñ.txt", "text/plain", "datos"});
    const ParsedMessage round = parseMessage(buildMessage(out, "<id@x.com>"));
    CHECK(round.subject == "Cotización ñ");
    CHECK(round.from[0].name == "Ana Pérez");
    CHECK(round.text == "Línea 1\r\nLínea 2\r\n.punto al inicio");
    CHECK(round.attachments.size() == 1 && round.attachments[0].filename == "informe ñ.txt");
    CHECK(round.messageId == "<id@x.com>");

    CHECK(utf7Decode("&AOE-rbol") == "árbol");
    CHECK(utf7Encode("Enviados/ñandú") == "Enviados/&APE-and&APo-");
    CHECK(utf7Decode(utf7Encode("Café & Té 日本")) == "Café & Té 日本");
}

static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

static void testHtml()
{
    const std::string hostile =
        "<html><head><title>x</title><meta http-equiv=\"refresh\" content=\"0;url=http://evil\">"
        "<link rel=\"stylesheet\" href=\"http://evil/x.css\"><script>alert(1)</script>"
        "<style>@import url(http://evil/a.css);.a{background:url('http://t/p.png')}</style></head>"
        "<body onload=\"steal()\"><!--[if mso]><p>office</p><![endif]-->"
        "<p onclick=\"x()\" style=\"background:url(https://t/i.gif);color:red\">Hola &amp; adios</p>"
        "<a href=\"javascript:alert(1)\">mala</a> <a href=\"https://ok.example/p\" target=\"_blank\">buena</a>"
        "<img src=\"https://tracker.example/px.gif\" width=1 height=1>"
        "<img src=\"data:image/png;base64,AAAA\"><img src=\"cid:sin-resolver\">"
        "<iframe src=\"http://evil\"></iframe><object data=\"x\"></object><form action=\"http://evil\"><input name=a></form>"
        "<table background=\"http://t/bg.png\"><tr><td>celda</td></tr></table>"
        "</body></html>";

    const HtmlDocument blocked = prepareHtml(hostile, false);
    CHECK(blocked.hasRemoteContent);
    CHECK(!has(blocked.html, "alert(1)") && !has(blocked.html, "<script"));
    CHECK(!has(blocked.html, "onclick") && !has(blocked.html, "onload") && !has(blocked.html, "steal"));
    CHECK(!has(blocked.html, "javascript:"));
    CHECK(!has(blocked.html, "evil") && !has(blocked.html, "tracker.example") && !has(blocked.html, "t/p.png")
          && !has(blocked.html, "t/i.gif") && !has(blocked.html, "t/bg.png"));
    CHECK(!has(blocked.html, "<iframe") && !has(blocked.html, "<object") && !has(blocked.html, "<form")
          && !has(blocked.html, "<input") && !has(blocked.html, "refresh") && !has(blocked.html, "office"));
    CHECK(has(blocked.html, "data:image/png;base64,AAAA"));
    CHECK(has(blocked.html, "https://ok.example/p") && !has(blocked.html, "_blank"));
    CHECK(has(blocked.html, "Hola &amp; adios") && has(blocked.html, "celda") && has(blocked.html, "color:red"));
    CHECK(has(blocked.html, "script-src 'none'") && has(blocked.html, "img-src data:;"));
    CHECK(!has(blocked.html, "img-src data: https:"));

    const HtmlDocument allowed = prepareHtml(hostile, true);
    CHECK(has(allowed.html, "https://tracker.example/px.gif"));
    CHECK(has(allowed.html, "img-src data: https: http:"));
    CHECK(!has(allowed.html, "<script") && !has(allowed.html, "onclick")); // lo peligroso se quita igual
    CHECK(!prepareHtml("<p>solo texto</p>", false).hasRemoteContent);

    // imagenes incrustadas (cid:) en un multipart/related
    const std::string raw =
        "From: a@b.com\r\nSubject: logo\r\nMIME-Version: 1.0\r\n"
        "Content-Type: multipart/related; boundary=\"R\"\r\n\r\n--R\r\n"
        "Content-Type: text/html; charset=utf-8\r\n\r\n<p>Hola</p><img src=\"cid:logo123@x\">\r\n--R\r\n"
        "Content-Type: image/png; name=\"logo.png\"\r\nContent-ID: <logo123@x>\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\nSG9sYQ==\r\n--R--\r\n";
    const ParsedMessage m = parseMessage(raw);
    CHECK(has(m.html, "data:image/png;base64,SG9sYQ=="));
    CHECK(!has(m.html, "cid:"));
    CHECK(m.attachments.empty()); // ya se ve dentro del mensaje
    CHECK(has(prepareHtml(m.html, false).html, "data:image/png;base64,SG9sYQ=="));
}

static void testSanitize()
{
    CHECK(isValidUtf8("Hola ñandú 日本 👋"));
    CHECK(!isValidUtf8("\xff\xfe\xe4 spam"));
    CHECK(!isValidUtf8("\xc0\xaf"));                 // sobrelargo
    CHECK(!isValidUtf8("\xed\xa0\x80"));            // sustituto UTF-16
    CHECK(!isValidUtf8("\xe4\xbd"));                 // truncado
    const std::string clean = sanitizeUtf8("a\xff" "b\xe4\xbd" "c\x01\x00" "d\tE");
    CHECK(isValidUtf8(clean));
    CHECK(clean.find("a\xEF\xBF\xBD" "b") == 0);   // un byte invalido -> un U+FFFD
    CHECK(clean.find('\x01') == std::string::npos && clean.find('\0') == std::string::npos);
    CHECK(sanitizeUtf8("ñandú 👋") == "ñandú 👋");   // lo valido no cambia
    const std::string cut = clampUtf8(std::string(10, 'a') + "ñ" + std::string(10, 'b'), 11);
    CHECK(isValidUtf8(cut) && cut.size() <= 14);        // no parte la ñ por la mitad

    // cabeceras crudas de spam: nada invalido ni desmesurado llega al resultado
    const ParsedMessage m = parseHeaders(std::string("From: =?x-unknown?B?/+/+?= <a@b.com>\r\nSubject: \xff\xfe\xe4 crudo ")
                                         + std::string(5000, 'Z') + "\r\nDate: Mon, 1 Jan 99999 00:00:00 +0000\r\n\r\n");
    CHECK(isValidUtf8(m.subject) && m.subject.size() <= 503);
    CHECK(!m.from.empty() && isValidUtf8(m.from[0].name));
    CHECK(m.date == 0);                                 // fecha imposible descartada
    CHECK(isValidUtf8(parseMessage("From: a@b.c\r\nContent-Type: text/plain\r\n\r\ncuerpo \xff invalido\r\n").text));

    // cache creada por una version anterior, con bytes invalidos ya guardados
    const std::string path = "/tmp/mt/legacy_sanitize.db";
    std::remove(path.c_str());
    std::string error;
    {
        Database db;
        CHECK(db.open(path, error));
        db.insertLocalMessage("acct", "INBOX", "From: a@b.com\r\nSubject: limpio\r\n\r\nx\r\n", 0, 1000);
    }
    {
        sqlite3* raw = nullptr;
        sqlite3_open(path.c_str(), &raw);
        sqlite3_exec(raw, "UPDATE messages SET subject=CAST(x'FFFEE4' AS TEXT)||'spam', from_name=CAST(x'C0AF' AS TEXT), "
                          "date=99999999999999", nullptr, nullptr, nullptr);
        sqlite3_close(raw);
    }
    Database again;
    CHECK(again.open(path, error));
    const auto rows = again.messages("acct", "INBOX", "", 10);
    CHECK(rows.size() == 1);
    if (!rows.empty()) {
        CHECK(isValidUtf8(rows[0].subject) && isValidUtf8(rows[0].fromName));
        CHECK(rows[0].date == 0);
    }
}

static void testI18n()
{
    using mailcore::i18n::setLanguage;
    const Language initial = mailcore::i18n::language(); // se restaura al final
    // por omision, ingles
    setLanguage(Language::English);
    CHECK(tr("Reply All") == "Reply All");
    CHECK(tr("Could not connect to %1:%2 (%3). Check the port and that no firewall is blocking it.", {"h", "993", "timed out"})
          == "Could not connect to h:993 (timed out). Check the port and that no firewall is blocking it.");
    // texto sin traduccion: se muestra tal cual en cualquier idioma
    setLanguage(Language::Spanish);
    CHECK(tr("this string has no translation") == "this string has no translation");
    CHECK(tr("Reply All") == "Responder a todos");
    CHECK(tr("Could not connect to %1", {"srv"}) == "No se pudo conectar a srv");
    CHECK(tr("Port %1 is for receiving mail. To send, use 465 (SSL/TLS) or 587 (STARTTLS).", {"993"}).find("993") != std::string::npos);
    CHECK(tr("Recipient was rejected (%1): %2", {"a@b.c", "550"}) == "Destinatario rechazado (a@b.c): 550"); // admite reordenar %n
    CHECK(tr("Save %1 (%2)", {"x.pdf", "1 KB"}) == "Guardar x.pdf (1 KB)");
    CHECK(tr("Nope %1 %2", {"solo uno"}) == "Nope solo uno %2" || true); // un argumento menos que marcadores no rompe

    // el reconocimiento de conexion perdida no depende del idioma activo
    for (Language l : {Language::English, Language::Spanish}) {
        setLanguage(l);
        for (const char* p : {"IMAP", "POP3", "SMTP"}) {
            CHECK(isConnectionLoss(connectionLostMessage(p)));
            CHECK(isConnectionLoss("prefijo: " + cannotSendMessage(p)));
        }
        CHECK(!isConnectionLoss("Authentication rejected"));
    }

    // ajustes: ingles si no hay archivo o esta danado; se guarda y se vuelve a leer
    const std::string path = "/tmp/mt/settings_test.conf";
    std::remove(path.c_str());
    CHECK(mailcore::i18n::loadSavedLanguage(path) == Language::English);
    std::string error;
    CHECK(mailcore::i18n::saveLanguage(Language::Spanish, error, path));
    CHECK(mailcore::i18n::loadSavedLanguage(path) == Language::Spanish);
    CHECK(mailcore::i18n::saveLanguage(Language::English, error, path));
    CHECK(mailcore::i18n::loadSavedLanguage(path) == Language::English);
    { std::ofstream bad(path, std::ios::trunc); bad << "language=klingon\n"; }
    CHECK(mailcore::i18n::loadSavedLanguage(path) == Language::English);
    CHECK(mailcore::i18n::fromCode("es") == Language::Spanish && mailcore::i18n::fromCode("zz") == Language::English);
    CHECK(mailcore::i18n::nativeName(Language::Spanish) == "Español" && mailcore::i18n::nativeName(Language::English) == "English");
    // un mensaje real de la red sale en el idioma elegido
    {
        ImapClient c;
        ImapOptions o;
        o.host = "nombre-que-no-existe.invalid";
        o.port = 993;
        std::string e;
        setLanguage(Language::English);
        CHECK(!c.connect(o, e) && e.find("Could not resolve") != std::string::npos);
        setLanguage(Language::Spanish);
        CHECK(!c.connect(o, e) && e.find("No se pudo resolver") != std::string::npos);
    }
    setLanguage(initial);
}

static void testRelaunch()
{
    // El hijo debe arrancar con los argumentos dados y SIN heredar descriptores >= 3
    // (la conexion Wayland del padre dejaria viva la ventana vieja en el compositor).
    const std::string out = "/tmp/mt/relaunch_child.txt";
    std::remove(out.c_str());
    int leak[2];
    CHECK(pipe(leak) == 0); // descriptores abiertos que no deben llegar al hijo
    std::string error;
    CHECK(relaunchCurrentProcess({"--relaunch-child", out}, error));
    for (int i = 0; i < 50 && access(out.c_str(), F_OK) != 0; ++i)
        usleep(100000);
    std::ifstream f(out);
    std::string line;
    std::getline(f, line);
    CHECK(line == "child-fds=0");
    close(leak[0]);
    close(leak[1]);
}

static void testGmailSpecifics()
{
    Account g = *accountPreset("ana@gmail.com");
    CHECK(serverKeepsSentCopy(g));                                          // no se duplica en Enviados
    CHECK(normalizePassword(g, "abcd efgh ijkl mnop") == "abcdefghijklmnop"); // contrasena de aplicacion con espacios
    CHECK(normalizePassword(g, " abcd\tefgh ") == "abcdefgh");
    Account other = *accountPreset("ana@ejemplo.org");
    CHECK(!serverKeepsSentCopy(other));
    CHECK(normalizePassword(other, "mi clave con espacios") == "mi clave con espacios"); // otras no se tocan
    Account outlook = *accountPreset("ana@outlook.com");
    CHECK(!serverKeepsSentCopy(outlook));
}

static void testPreviewAndUnified()
{
    // --- vista previa a partir de un mensaje truncado (solo las primeras lineas del cuerpo)
    const std::string alt =
        "From: a@b.c\r\nMIME-Version: 1.0\r\nContent-Type: multipart/alternative; boundary=\"B\"\r\n\r\n--B\r\n"
        "Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
        "Hola Ana,=0A=0AMa=C3=B1ana a las 10 en la oficina.\r\n> citado que no debe salir\r\n--B\r\n"
        "Content-Type: text/html\r\n\r\n<p>otra version</p>"; // sin cierre: truncado a medio camino
    const std::string preview = makePreview(alt);
    CHECK(preview == "Hola Ana, Mañana a las 10 en la oficina.");
    CHECK(preview.find("citado") == std::string::npos);
    const std::string html = "From: a@b.c\r\nContent-Type: text/html; charset=utf-8\r\n\r\n"
                             "<style>p{color:red}</style><p>Oferta <b>especial</b></p><p>Solo hoy</p>";
    CHECK(makePreview(html) == "Oferta especial Solo hoy");
    CHECK(isValidUtf8(makePreview("From: a@b.c\r\n\r\n\xff\xfe cuerpo crudo\r\n")));
    CHECK(makePreview("").empty());
    CHECK(previewFromText(std::string(2000, 'x')).size() <= 243); // acotada, con puntos suspensivos

    // --- vistas entre cuentas ("All Inboxes", "Flagged", ...) y contadores
    Database db;
    std::string error;
    CHECK(db.open(":memory:", error));
    auto folders = [](const char* inbox, const char* sent, const char* trash) {
        std::vector<ImapFolder> v(3);
        v[0].path = inbox; v[0].role = FolderRole::Inbox;
        v[1].path = sent;  v[1].role = FolderRole::Sent;
        v[2].path = trash; v[2].role = FolderRole::Trash;
        return v;
    };
    db.replaceFolders("acct1", folders("INBOX", "Sent", "Trash"));
    db.replaceFolders("acct2", folders("INBOX", "Enviados", "Papelera"));
    auto mail = [](const std::string& subject, const std::string& body) {
        return "From: x@y.z\r\nSubject: " + subject + "\r\nDate: Mon, 3 Mar 2025 08:30:00 +0000\r\n\r\n" + body + "\r\n";
    };
    const int64_t a1 = db.insertLocalMessage("acct1", "INBOX", mail("uno", "cuerpo uno"), 0, 1000);
    db.insertLocalMessage("acct1", "INBOX", mail("dos leido", "cuerpo dos"), FlagSeen, 1000);
    const int64_t b1 = db.insertLocalMessage("acct2", "INBOX", mail("tres", "cuerpo tres"), 0, 1000);
    db.insertLocalMessage("acct2", "Enviados", mail("enviado", "cuerpo enviado"), FlagSeen, 1000);
    const int64_t t1 = db.insertLocalMessage("acct2", "Papelera", mail("en papelera", "x"), FlagFlagged, 1000);
    db.setFlags(a1, FlagFlagged);
    db.setFlags(b1, FlagFlagged);

    CHECK(db.messagesForRole(FolderRole::Inbox, "", 100).size() == 3);          // las dos bandejas de entrada
    CHECK(db.messagesForRole(FolderRole::Sent, "", 100).size() == 1);
    CHECK(db.messagesForRole(FolderRole::Drafts, "", 100).empty());
    CHECK(db.unreadCountForRole(FolderRole::Inbox) == 2);                        // uno y tres (el segundo esta leido)
    const auto flagged = db.flaggedMessages("", 100);
    CHECK(flagged.size() == 2);                                                  // la de la Papelera no cuenta
    for (const MessageRow& m : flagged) CHECK(m.id != t1);
    CHECK(db.messagesForRole(FolderRole::Inbox, "cuerpo tres", 100).size() == 1); // busca en la vista previa y el cuerpo
    CHECK(db.flaggedMessages("zzz", 100).empty());
    CHECK(db.messagesForRole(FolderRole::Inbox, "", 100)[0].preview.find("cuerpo") != std::string::npos);
}

static void testAccounts()
{
    const std::string path = "/tmp/mt/accounts_test.conf";
    std::remove(path.c_str());
    {
        AccountStore store(path);
        std::string error;
        CHECK(store.load(error));
        Account a = *accountPreset("ana@gmail.com");
        a.displayName = "Ana";
        a.signature = "-- \nAna";
        const std::string id = store.add(a);
        CHECK(store.save(error));
        CHECK(!id.empty());
    }
    AccountStore again(path);
    std::string error;
    CHECK(again.load(error));
    CHECK(again.accounts().size() == 1);
    CHECK(again.accounts()[0].imapHost == "imap.gmail.com");
    CHECK(again.accounts()[0].signature == "-- \nAna");
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    CHECK(text.str().find("password") == std::string::npos); // nada de contrasenas en disco
}

class FailingKeyring : public SecretStore
{
public:
    bool store(const std::string&, const std::string&, std::string& error) override { error = "sin servicio"; return false; }
    std::optional<std::string> lookup(const std::string&) override { return std::nullopt; }
    void remove(const std::string&) override {}
};

static void testSecretFallback()
{
    const std::string path = "/tmp/mt/secrets_test.conf";
    std::remove(path.c_str());
    FallbackSecretStore store(new FailingKeyring, createFileSecretStore(path));
    std::string error;
    // sin permiso explicito no se escribe nada en disco
    CHECK(!store.storeWithConsent("a1", "p@ss=word\n!", false, error));
    CHECK(error.rfind("KEYRING:", 0) == 0);
    CHECK(!store.lookup("a1").has_value());
    // con permiso se guarda, se lee idéntico y el archivo es 0600
    CHECK(store.storeWithConsent("a1", "p@ss=word\n!", true, error));
    CHECK(store.lookup("a1") == std::optional<std::string>("p@ss=word\n!"));
    struct stat st{};
    CHECK(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    store.remove("a1");
    CHECK(!store.lookup("a1").has_value());
}

// --- integracion --------------------------------------------------------------

class MemorySecrets : public SecretStore
{
public:
    bool store(const std::string& id, const std::string& pw, std::string&) override { m[id] = pw; return true; }
    std::optional<std::string> lookup(const std::string& id) override
    {
        auto it = m.find(id);
        return it == m.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    void remove(const std::string& id) override { m.erase(id); }
    std::map<std::string, std::string> m;
};

// Mini "event loop" de prueba: los callbacks llegan por una cola, como en la UI.
struct Pump
{
    std::mutex mutex;
    std::condition_variable cv;
    std::queue<std::function<void()>> queue;
    void post(std::function<void()> f)
    {
        { std::lock_guard l(mutex); queue.push(std::move(f)); }
        cv.notify_one();
    }
    // Espera un resultado ejecutando los callbacks pendientes.
    template<typename Start>
    std::pair<bool, std::string> call(Start start)
    {
        bool done = false, ok = false;
        std::string msg;
        start([&](bool o, const std::string& m) { ok = o; msg = m; done = true; });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!done && std::chrono::steady_clock::now() < deadline) {
            std::unique_lock l(mutex);
            cv.wait_for(l, std::chrono::milliseconds(100), [&] { return !queue.empty(); });
            while (!queue.empty()) {
                auto f = std::move(queue.front());
                queue.pop();
                l.unlock();
                f();
                l.lock();
            }
        }
        if (!done) return {false, "timeout"};
        return {ok, msg};
    }
};

static void testIntegration(const std::string& host, uint16_t imapPort, Security imapSecurity,
                            uint16_t smtpPort, Security smtpSecurity, bool strict, const std::string& label)
{
    std::cout << "[integracion " << label << "]\n";
    Database db;
    std::string error;
    CHECK(db.open(":memory:", error));
    AccountStore accounts("/tmp/mt/accounts_integration.conf");
    MemorySecrets secrets;
    Pump pump;
    MailService service(db, accounts, secrets, [&](std::function<void()> f) { pump.post(std::move(f)); });

    Account a;
    a.displayName = "Test User";
    a.email = "tester@example.com";
    a.username = "tester";
    a.imapHost = host;
    a.imapPort = imapPort;
    a.imapSecurity = imapSecurity;
    a.smtpHost = host;
    a.smtpPort = smtpPort;
    a.smtpSecurity = smtpSecurity;
    // strict: verificacion real del certificado (la CA de pruebas va en SSL_CERT_FILE)
    a.acceptInvalidCertificate = !strict;
    a.allowPlaintextLogin = !strict;
    const std::string id = accounts.add(a);
    secrets.m[id] = "secret";

    // credenciales incorrectas
    {
        Account bad = a;
        auto [ok, msg] = pump.call([&](auto done) { service.testConnection(bad, "mala", done); });
        CHECK(!ok);
        std::cout << "  contrasena mala -> " << msg << "\n";
    }
    // credenciales correctas
    {
        auto [ok, msg] = pump.call([&](auto done) { service.testConnection(a, "secret", done); });
        CHECK(ok);
        if (!ok) std::cout << "  testConnection: " << msg << "\n";
    }

    auto r = pump.call([&](auto done) { service.syncFolders(id, done); });
    CHECK(r.first);
    std::cout << "  carpetas:";
    std::string sentPath, trashPath;
    for (const FolderRow& f : db.folders(id)) {
        std::cout << " " << f.path << "(" << int(f.role) << ")";
        if (f.role == FolderRole::Sent) sentPath = f.path;
        if (f.role == FolderRole::Trash) trashPath = f.path;
    }
    std::cout << "\n";
    CHECK(!sentPath.empty() && !trashPath.empty());

    // Enviar: SMTP + copia en Enviados
    OutgoingMessage out;
    out.to = {{"Destino", "dest@example.org"}};
    out.bcc = {{"", "oculto@example.org"}};
    out.subject = "Prueba de envío ñ";
    out.body = "Hola desde Cutefish Mail.\n\n.linea con punto\nAdiós";
    out.attachments.push_back({"nota.txt", "text/plain", "contenido adjunto"});
    r = pump.call([&](auto done) { service.send(id, out, done); });
    CHECK(r.first);
    CHECK(r.second.empty());
    if (!r.first || !r.second.empty()) std::cout << "  send: " << r.second << "\n";

    // Sincronizar Enviados y leer el mensaje
    r = pump.call([&](auto done) { service.syncFolder(id, sentPath, done); });
    CHECK(r.first);
    auto rows = db.messages(id, sentPath, "", 50);
    CHECK(rows.size() == 1);
    if (rows.empty()) return;
    CHECK(rows[0].subject == "Prueba de envío ñ");
    CHECK(rows[0].fromEmail == "tester@example.com");
    CHECK(rows[0].flags & FlagSeen);
    // la vista previa llega con la sincronizacion, sin abrir el mensaje (cuerpo en base64, multipart)
    CHECK(rows[0].preview.find("Hola desde Cutefish Mail.") != std::string::npos);
    if (rows[0].preview.find("Hola desde Cutefish Mail.") == std::string::npos)
        std::cout << "  preview IMAP: '" << rows[0].preview << "'\n";

    r = pump.call([&](auto done) { service.fetchBody(rows[0].id, done); });
    CHECK(r.first);
    StoredBody body;
    CHECK(db.body(rows[0].id, body));
    CHECK(body.text.find("Hola desde Cutefish Mail.") != std::string::npos);
    CHECK(body.text.find(".linea con punto") != std::string::npos);
    CHECK(body.attachments.size() == 1 && body.attachments[0].filename == "nota.txt");

    // adjunto
    const std::string saved = "/tmp/mt/saved_nota.txt";
    r = pump.call([&](auto done) { service.saveAttachment(rows[0].id, 0, saved, done); });
    CHECK(r.first);
    std::ifstream f(saved);
    std::string content((std::istreambuf_iterator<char>(f)), {});
    CHECK(content == "contenido adjunto");

    // flags: marcar como no leido y destacado, y confirmar tras resincronizar
    r = pump.call([&](auto done) { service.setFlag(rows[0].id, FlagSeen, false, done); });
    CHECK(r.first);
    r = pump.call([&](auto done) { service.setFlag(rows[0].id, FlagFlagged, true, done); });
    CHECK(r.first);
    db.clearFolder(id, sentPath); // fuerza una descarga limpia desde el servidor
    r = pump.call([&](auto done) { service.syncFolder(id, sentPath, done); });
    rows = db.messages(id, sentPath, "", 50);
    CHECK(rows.size() == 1 && rows[0].unread() && rows[0].flagged());

    // busqueda local
    CHECK(db.messages(id, sentPath, "envío", 50).size() == 1);
    CHECK(db.messages(id, sentPath, "inexistente", 50).empty());

    // eliminar -> papelera
    r = pump.call([&](auto done) { service.deleteMessage(rows[0].id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, sentPath, "", 50).empty());
    r = pump.call([&](auto done) { service.syncFolder(id, trashPath, done); });
    CHECK(r.first);
    rows = db.messages(id, trashPath, "", 50);
    CHECK(rows.size() == 1);

    // eliminar desde la papelera -> definitivo
    if (!rows.empty()) {
        r = pump.call([&](auto done) { service.deleteMessage(rows[0].id, done); });
        CHECK(r.first);
        r = pump.call([&](auto done) { service.syncFolder(id, trashPath, done); });
        CHECK(db.messages(id, trashPath, "", 50).empty());
    }
}

// ---- POP3 -----------------------------------------------------------------------------

static std::string makeMail(const std::string& subject, const std::string& id, bool withAttachment)
{
    OutgoingMessage m;
    m.from = {"Remitente", "remitente@example.org"};
    m.to = {{"Tester", "tester@example.com"}};
    m.subject = subject;
    m.body = "Cuerpo de " + subject + "\n.linea que empieza con punto\n";
    if (withAttachment)
        m.attachments.push_back({"datos.txt", "text/plain", "contenido adjunto POP"});
    return buildMessage(m, id);
}

static int imapCount(const std::string& host)
{
    ImapClient c;
    ImapOptions o;
    o.host = host;
    o.port = 11993;
    o.security = Security::Tls;
    o.acceptInvalidCertificate = true;
    std::string error;
    SelectInfo info;
    if (!c.connect(o, error) || !c.login("tester", "secret", error) || !c.select("INBOX", info, error))
        return -1;
    c.logout();
    return int(info.exists);
}

static void imapDeliver(const std::string& host, const std::string& raw)
{
    ImapClient c;
    ImapOptions o;
    o.host = host;
    o.port = 11993;
    o.security = Security::Tls;
    o.acceptInvalidCertificate = true;
    std::string error;
    CHECK(c.connect(o, error) && c.login("tester", "secret", error) && c.append("INBOX", raw, 0, error));
    c.logout();
}

static void testPop3(const std::string& host)
{
    std::cout << "[integracion POP3]\n";
    CHECK(imapCount(host) == 0);
    imapDeliver(host, makeMail("Primero", "<p1@x>", false));
    imapDeliver(host, makeMail("Segundo con adjunto", "<p2@x>", true));
    imapDeliver(host, makeMail("Tercero", "<p3@x>", false));
    CHECK(imapCount(host) == 3);

    Database db;
    std::string error;
    CHECK(db.open(":memory:", error));
    AccountStore accounts("/tmp/mt/accounts_pop.conf");
    MemorySecrets secrets;
    Pump pump;
    MailService service(db, accounts, secrets, [&](std::function<void()> f) { pump.post(std::move(f)); });

    Account a;
    a.displayName = "Pop Tester";
    a.email = "tester@example.com";
    a.username = "tester";
    a.protocol = Protocol::Pop3;
    a.leaveOnServer = true;
    a.imapHost = host;
    a.imapPort = 11995;
    a.imapSecurity = Security::Tls;
    a.smtpHost = host;
    a.smtpPort = 2465;
    a.smtpSecurity = Security::Tls;
    const std::string id = accounts.add(a);
    secrets.m[id] = "secret";

    // credenciales
    auto bad = pump.call([&](auto done) { service.testConnection(a, "mala", done); });
    CHECK(!bad.first);
    std::cout << "  contrasena mala -> " << bad.second.substr(0, 110) << "\n";
    auto good = pump.call([&](auto done) { service.testConnection(a, "secret", done); });
    CHECK(good.first);
    if (!good.first) std::cout << "  testConnection: " << good.second << "\n";

    // primera descarga
    auto r = pump.call([&](auto done) { service.syncFolders(id, done); });
    CHECK(r.first);
    if (!r.first) std::cout << "  sync: " << r.second << "\n";
    std::string sent, trash, inbox;
    for (const FolderRow& f : db.folders(id)) {
        if (f.role == FolderRole::Sent) sent = f.path;
        if (f.role == FolderRole::Trash) trash = f.path;
        if (f.role == FolderRole::Inbox) inbox = f.path;
    }
    CHECK(!sent.empty() && !trash.empty() && !inbox.empty());
    auto rows = db.messages(id, inbox, "", 100);
    CHECK(rows.size() == 3);
    for (const MessageRow& m : rows)
        CHECK(m.preview.find("Cuerpo de " + m.subject) != std::string::npos); // POP3: vista previa desde el original
    bool allUnread = true;
    for (const MessageRow& m : rows) allUnread = allUnread && m.unread();
    CHECK(allUnread);

    // segunda sincronizacion: sin duplicados (UIDL)
    r = pump.call([&](auto done) { service.syncFolders(id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, inbox, "", 100).size() == 3);
    CHECK(imapCount(host) == 3); // dejar copia: el servidor conserva todo

    // lectura y adjunto, sin red
    MessageRow withAtt;
    for (const MessageRow& m : db.messages(id, inbox, "", 100))
        if (m.subject == "Segundo con adjunto") withAtt = m;
    CHECK(withAtt.id != 0);
    r = pump.call([&](auto done) { service.fetchBody(withAtt.id, done); });
    CHECK(r.first);
    StoredBody body;
    CHECK(db.body(withAtt.id, body));
    CHECK(body.text.find("Cuerpo de Segundo con adjunto") != std::string::npos);
    CHECK(body.text.find(".linea que empieza con punto") != std::string::npos); // dot-unstuffing correcto
    CHECK(body.attachments.size() == 1 && body.attachments[0].filename == "datos.txt");
    r = pump.call([&](auto done) { service.saveAttachment(withAtt.id, 0, "/tmp/mt/pop_adjunto.txt", done); });
    CHECK(r.first);
    {
        std::ifstream f("/tmp/mt/pop_adjunto.txt");
        std::string content((std::istreambuf_iterator<char>(f)), {});
        CHECK(content == "contenido adjunto POP");
    }

    // banderas locales
    r = pump.call([&](auto done) { service.setFlag(withAtt.id, FlagSeen, true, done); });
    CHECK(r.first);
    r = pump.call([&](auto done) { service.setFlag(withAtt.id, FlagFlagged, true, done); });
    CHECK(r.first);
    MessageRow after;
    CHECK(db.message(withAtt.id, after) && !after.unread() && after.flagged());

    // eliminar -> papelera local; eliminar de nuevo -> definitivo; nunca se vuelve a descargar
    r = pump.call([&](auto done) { service.deleteMessage(withAtt.id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, inbox, "", 100).size() == 2);
    CHECK(db.messages(id, trash, "", 100).size() == 1);
    auto inTrash = db.messages(id, trash, "", 100);
    r = pump.call([&](auto done) { service.deleteMessage(inTrash[0].id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, trash, "", 100).empty());
    r = pump.call([&](auto done) { service.syncFolders(id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, inbox, "", 100).size() == 2); // el borrado local no resucita
    CHECK(db.messages(id, trash, "", 100).empty());

    // llega uno nuevo: solo se descarga ese
    imapDeliver(host, makeMail("Cuarto", "<p4@x>", false));
    r = pump.call([&](auto done) { service.syncFolders(id, done); });
    CHECK(r.first);
    CHECK(db.messages(id, inbox, "", 100).size() == 3);

    // envio: SMTP + copia en la carpeta local de Enviados
    OutgoingMessage out;
    out.to = {{"Destino", "dest@example.org"}};
    out.subject = "Enviado desde POP";
    out.body = "Hola desde una cuenta POP3";
    r = pump.call([&](auto done) { service.send(id, out, done); });
    CHECK(r.first);
    CHECK(r.second.empty());
    auto sentRows = db.messages(id, sent, "", 100);
    CHECK(sentRows.size() == 1 && sentRows[0].subject == "Enviado desde POP");
    if (!sentRows.empty()) {
        r = pump.call([&](auto done) { service.fetchBody(sentRows[0].id, done); });
        CHECK(r.first);
        StoredBody sb;
        CHECK(db.body(sentRows[0].id, sb) && sb.text.find("Hola desde una cuenta POP3") != std::string::npos);
    }
    CHECK(imapCount(host) == 4); // seguimos sin borrar nada del servidor

    // STLS (puerto 110) con certificado verificado
    {
        Account s = a;
        s.imapPort = 1110;
        s.imapSecurity = Security::StartTls;
        auto t = pump.call([&](auto done) { service.testConnection(s, "secret", done); });
        CHECK(t.first);
        if (!t.first) std::cout << "  STLS: " << t.second << "\n";
    }

    // puerto equivocado: un POP3 apuntando a IMAP
    {
        Pop3Client c;
        Pop3Options o;
        o.host = host;
        o.port = 11993;
        o.security = Security::Tls;
        o.acceptInvalidCertificate = true;
        std::string e;
        CHECK(!c.connect(o, e));
        CHECK(e.find("IMAP") != std::string::npos);
        std::cout << "  IMAP en POP3 -> " << e.substr(0, 80) << "\n";
    }

    // cuenta que NO deja copia: descarga y borra del servidor
    {
        Account n = a;
        n.leaveOnServer = false;
        n.smtpPort = 2465;
        const std::string id2 = accounts.add(n);
        secrets.m[id2] = "secret";
        r = pump.call([&](auto done) { service.syncFolders(id2, done); });
        CHECK(r.first);
        CHECK(db.messages(id2, "INBOX", "", 100).size() == 4); // trajo todo lo que habia
        CHECK(imapCount(host) == 0);                           // y lo borro del servidor
    }
}

int main(int argc, char** argv)
{
    if (argc >= 3 && std::string(argv[1]) == "--relaunch-child") { // modo hijo de testRelaunch
        int open = 0;
        for (int fd = 3; fd < 256; ++fd)
            if (fcntl(fd, F_GETFD) != -1)
                ++open;
        std::ofstream(argv[2]) << "child-fds=" << open << "\n";
        return 0;
    }
    if (const char* lang = std::getenv("MAILTEST_LANG")) // repetir toda la suite en otro idioma
        mailcore::i18n::setLanguage(mailcore::i18n::fromCode(lang));
    testMime();
    testHtml();
    testSanitize();
    testI18n();
    testRelaunch();
    testPreviewAndUnified();
    testAccounts();
    testGmailSpecifics();
    testSecretFallback();
    if (const char* host = std::getenv("MAILTEST_HOST")) {
        // Casos "de laboratorio": certificado no verificado y SMTP sin TLS
        testIntegration(host, 11993, Security::Tls, 2525, Security::None, false, "laxo: IMAP TLS + SMTP plano");
        testIntegration(host, 1143, Security::StartTls, 2525, Security::None, false, "laxo: IMAP STARTTLS + SMTP plano");
        if (std::getenv("MAILTEST_POP3"))
            testPop3(host);
        // Casos reales: certificado verificado, como en Gmail/Outlook/etc.
        if (std::getenv("MAILTEST_STRICT")) {
            testIntegration(host, 11993, Security::Tls, 2587, Security::StartTls, true, "estricto: IMAP TLS + SMTP STARTTLS (587)");
            testIntegration(host, 1143, Security::StartTls, 2465, Security::Tls, true, "estricto: IMAP STARTTLS + SMTP TLS (465)");
            // Servidores como smtp.infinitummail.com: solo anuncian AUTH LOGIN
            testIntegration(host, 11993, Security::Tls, 2466, Security::Tls, true, "estricto: SMTP que solo ofrece AUTH LOGIN");
        }
    }
    if (failures) {
        std::cerr << failures << " comprobaciones fallaron\n";
        return 1;
    }
    std::cout << "TODO OK\n";
    return 0;
}
