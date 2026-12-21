#include "smtp.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "errors.h"
#include "hints.h"
#include "i18n.h"
#include "log.h"
#include "mime.h"

namespace mailcore {

namespace {

struct Reply
{
    int code = 0;
    std::vector<std::string> lines; // texto sin el codigo
    std::string text() const
    {
        std::string out;
        for (const std::string& l : lines)
            out += (out.empty() ? "" : " ") + l;
        return out;
    }
};

bool readReply(TlsSocket& socket, Reply& reply, std::string& error)
{
    reply = {};
    for (;;) {
        std::string line;
        if (!socket.readLine(line) || line.size() < 3) {
            error = connectionLostMessage("SMTP");
            return false;
        }
        reply.code = std::atoi(line.substr(0, 3).c_str());
        reply.lines.push_back(line.size() > 4 ? line.substr(4) : std::string());
        if (line.size() == 3 || line[3] != '-')
            return true;
    }
}

bool exchange(TlsSocket& socket, const std::string& command, Reply& reply, std::string& error,
              bool secret = false)
{
    logLine("smtp", "> " + (secret ? std::string("AUTH ****") : command.substr(0, 100)));
    if (!socket.writeAll(command + "\r\n")) {
        error = cannotSendMessage("SMTP");
        return false;
    }
    if (!readReply(socket, reply, error)) {
        logLine("smtp", "< " + error);
        return false;
    }
    logLine("smtp", "< " + std::to_string(reply.code) + " " + reply.text().substr(0, 120));
    return true;
}

bool hasExtension(const Reply& ehlo, const std::string& name)
{
    for (const std::string& line : ehlo.lines) {
        std::string up = line;
        std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        if (up.rfind(name, 0) == 0)
            return true;
    }
    return false;
}

bool cleanAddress(const std::string& address)
{
    return address.find_first_of("\r\n<> ") == std::string::npos && address.find('@') != std::string::npos;
}

} // namespace

namespace {

// Mecanismos SASL anunciados en la respuesta a EHLO ("AUTH PLAIN LOGIN" o "AUTH=LOGIN").
std::vector<std::string> advertisedMechanisms(const Reply& ehlo)
{
    std::vector<std::string> out;
    for (const std::string& line : ehlo.lines) {
        std::string up = line;
        std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        if (up.rfind("AUTH", 0) != 0 || up.size() < 5 || (up[4] != ' ' && up[4] != '='))
            continue;
        std::string token;
        for (const char c : up.substr(5) + " ") {
            if (c == ' ' || c == '=') {
                if (!token.empty() && std::find(out.begin(), out.end(), token) == out.end())
                    out.push_back(token);
                token.clear();
            } else {
                token += c;
            }
        }
    }
    return out;
}

// Cancela una autenticacion a medias (el servidor espera una respuesta SASL).
void cancelAuth(TlsSocket& socket)
{
    Reply ignored;
    std::string e;
    exchange(socket, "*", ignored, e);
}

bool authPlain(TlsSocket& socket, const SmtpOptions& o, Reply& reply, std::string& error)
{
    const std::string blob = base64Encode(std::string("\0", 1) + o.username + std::string("\0", 1) + o.password, false);
    if (!exchange(socket, "AUTH PLAIN " + blob, reply, error, true))
        return false;
    if (reply.code == 334) { // el servidor no admite respuesta inicial: la pide aparte
        if (!exchange(socket, blob, reply, error, true))
            return false;
    }
    return reply.code == 235;
}

bool authLogin(TlsSocket& socket, const SmtpOptions& o, Reply& reply, std::string& error)
{
    if (!exchange(socket, "AUTH LOGIN", reply, error))
        return false;
    if (reply.code != 334)
        return false;
    if (!exchange(socket, base64Encode(o.username, false), reply, error, true))
        return false;
    if (reply.code != 334) {
        return reply.code == 235;
    }
    if (!exchange(socket, base64Encode(o.password, false), reply, error, true))
        return false;
    return reply.code == 235;
}

// Elige el mecanismo segun lo que anuncia el servidor y sigue su dialogo.
bool authenticate(TlsSocket& socket, const SmtpOptions& o, const Reply& ehlo, std::string& error)
{
    std::vector<std::string> mechanisms = advertisedMechanisms(ehlo);
    auto offered = [&](const char* name) {
        return std::find(mechanisms.begin(), mechanisms.end(), name) != mechanisms.end();
    };
    logLine("smtp", "advertised AUTH mechanisms: "
                        + (mechanisms.empty() ? std::string("(none)") : [&] {
                              std::string joined;
                              for (const std::string& m : mechanisms)
                                  joined += (joined.empty() ? "" : " ") + m;
                              return joined;
                          }()));
    if (mechanisms.empty()) {
        error = tr("The SMTP server offers no authentication. If you use port 587 or 25, enable STARTTLS; "
                   "many servers only offer AUTH after the connection is encrypted.");
        return false;
    }
    if (!offered("PLAIN") && !offered("LOGIN")) {
        error = tr("The server only offers unsupported authentication mechanisms (%1...). This client supports PLAIN and LOGIN.",
                   {mechanisms.front()});
        return false;
    }

    Reply reply;
    if (offered("PLAIN")) {
        if (authPlain(socket, o, reply, error))
            return true;
        if (!error.empty()) // fallo de red, no del servidor
            return false;
        if (reply.code == 334)
            cancelAuth(socket);
        // credenciales malas, o no hay otro mecanismo: no insistir (evita bloqueos de la cuenta)
        if (reply.code == 535 || !offered("LOGIN")) {
            error = tr("SMTP authentication rejected (%1). %2", {reply.text(), authenticationHint(o.host)});
            return false;
        }
        // PLAIN rechazado por otro motivo: se prueba LOGIN
    }
    const bool ok = authLogin(socket, o, reply, error);
    if (!ok && error.empty())
        error = tr("SMTP authentication rejected (%1). %2", {reply.text(), authenticationHint(o.host)});
    return ok;
}

// Conecta, negocia TLS y autentica. Deja la sesion lista para MAIL FROM.
bool openSession(TlsSocket& socket, const SmtpOptions& o, std::string& error)
{
    if (!socket.connect(o.host, o.port, o.security, o.acceptInvalidCertificate, error))
        return false;

    Reply reply;
    if (!readReply(socket, reply, error))
        return false;
    if (reply.code != 220) {
        error = reply.code == 0 || reply.code == 3 || reply.text().rfind("OK", 0) == 0
                    ? tr("That port does not look like SMTP (sending). The usual ones are 465 (SSL/TLS) and 587 (STARTTLS).")
                    : tr("Unexpected SMTP greeting: %1", {reply.text()});
        return false;
    }
    if (!exchange(socket, "EHLO " + o.clientName, reply, error))
        return false;
    if (reply.code != 250) {
        error = tr("EHLO was rejected: %1", {reply.text()});
        return false;
    }
    if (o.security == Security::StartTls) {
        if (!hasExtension(reply, "STARTTLS")) {
            error = tr("The SMTP server does not support STARTTLS");
            return false;
        }
        if (!exchange(socket, "STARTTLS", reply, error))
            return false;
        if (reply.code != 220) {
            error = tr("STARTTLS was rejected: %1", {reply.text()});
            return false;
        }
        if (!socket.startTls(error))
            return false;
        if (!exchange(socket, "EHLO " + o.clientName, reply, error))
            return false;
        if (reply.code != 250) {
            error = tr("EHLO was rejected: %1", {reply.text()});
            return false;
        }
    }

    if (!o.username.empty()) {
        if (!socket.isEncrypted() && !o.allowPlaintextLogin) {
            error = tr("The connection is not encrypted; refusing to send the password");
            return false;
        }
        if (!authenticate(socket, o, reply, error))
            return false;
    }
    return true;
}

} // namespace

bool smtpCheck(const SmtpOptions& options, std::string& error)
{
    TlsSocket socket;
    if (!openSession(socket, options, error))
        return false;
    Reply reply;
    std::string ignored;
    exchange(socket, "QUIT", reply, ignored);
    return true;
}

bool smtpSend(const SmtpOptions& o, const std::string& from, const std::vector<std::string>& recipients,
              const std::string& rawMessage, std::string& error)
{
    if (!cleanAddress(from)) {
        error = tr("Invalid sender");
        return false;
    }
    for (const std::string& r : recipients) {
        if (!cleanAddress(r)) {
            error = tr("Invalid recipient: %1", {r});
            return false;
        }
    }
    if (recipients.empty()) {
        error = tr("At least one recipient is required");
        return false;
    }

    TlsSocket socket;
    if (!openSession(socket, o, error))
        return false;
    Reply reply;

    if (!exchange(socket, "MAIL FROM:<" + from + ">", reply, error))
        return false;
    if (reply.code != 250) {
        error = tr("Sender was rejected: %1", {reply.text()});
        return false;
    }
    for (const std::string& r : recipients) {
        if (!exchange(socket, "RCPT TO:<" + r + ">", reply, error))
            return false;
        if (reply.code != 250 && reply.code != 251) {
            error = tr("Recipient was rejected (%1): %2", {r, reply.text()});
            return false;
        }
    }
    if (!exchange(socket, "DATA", reply, error))
        return false;
    if (reply.code != 354) {
        error = tr("DATA was rejected: %1", {reply.text()});
        return false;
    }

    // dot-stuffing
    std::string data;
    data.reserve(rawMessage.size() + 16);
    bool lineStart = true;
    for (const char c : rawMessage) {
        if (lineStart && c == '.')
            data += '.';
        data += c;
        lineStart = c == '\n';
    }
    if (data.size() < 2 || data.substr(data.size() - 2) != "\r\n")
        data += "\r\n";
    data += ".\r\n";
    if (!socket.writeAll(data)) {
        error = tr("Could not send the message");
        return false;
    }
    if (!readReply(socket, reply, error))
        return false;
    if (reply.code != 250) {
        error = tr("The server rejected the message: %1", {reply.text()});
        return false;
    }
    std::string ignored;
    exchange(socket, "QUIT", reply, ignored);
    return true;
}

} // namespace mailcore
