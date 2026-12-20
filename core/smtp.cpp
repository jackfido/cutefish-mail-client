#include "smtp.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "hints.h"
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
            error = "Se perdio la conexion con el servidor SMTP";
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
        error = "No se pudo enviar el comando SMTP";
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

// Conecta, negocia TLS y autentica. Deja la sesion lista para MAIL FROM.
bool openSession(TlsSocket& socket, const SmtpOptions& o, std::string& error)
{
    if (!socket.connect(o.host, o.port, o.security, o.acceptInvalidCertificate, error))
        return false;

    Reply reply;
    if (!readReply(socket, reply, error))
        return false;
    if (reply.code != 220) {
        error = "Saludo SMTP inesperado: " + reply.text();
        return false;
    }
    if (!exchange(socket, "EHLO " + o.clientName, reply, error))
        return false;
    if (reply.code != 250) {
        error = "EHLO rechazado: " + reply.text();
        return false;
    }
    if (o.security == Security::StartTls) {
        if (!hasExtension(reply, "STARTTLS")) {
            error = "El servidor SMTP no soporta STARTTLS";
            return false;
        }
        if (!exchange(socket, "STARTTLS", reply, error))
            return false;
        if (reply.code != 220) {
            error = "STARTTLS rechazado: " + reply.text();
            return false;
        }
        if (!socket.startTls(error))
            return false;
        if (!exchange(socket, "EHLO " + o.clientName, reply, error))
            return false;
        if (reply.code != 250) {
            error = "EHLO rechazado: " + reply.text();
            return false;
        }
    }

    if (!o.username.empty()) {
        if (!socket.isEncrypted() && !o.allowPlaintextLogin) {
            error = "La conexion no esta cifrada; se rechazo enviar la contrasena";
            return false;
        }
        const std::string plain = std::string("\0", 1) + o.username + std::string("\0", 1) + o.password;
        if (!exchange(socket, "AUTH PLAIN " + base64Encode(plain, false), reply, error, true))
            return false;
        if (reply.code != 235) {
            // alternativa: AUTH LOGIN
            if (!exchange(socket, "AUTH LOGIN", reply, error))
                return false;
            if (reply.code == 334 && exchange(socket, base64Encode(o.username, false), reply, error, true)
                && reply.code == 334 && exchange(socket, base64Encode(o.password, false), reply, error, true)
                && reply.code == 235) {
                // autenticado
            } else {
                error = "Autenticacion SMTP rechazada (" + reply.text() + "). " + authenticationHint(o.host);
                return false;
            }
        }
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
        error = "Remitente no valido";
        return false;
    }
    for (const std::string& r : recipients) {
        if (!cleanAddress(r)) {
            error = "Destinatario no valido: " + r;
            return false;
        }
    }
    if (recipients.empty()) {
        error = "Falta al menos un destinatario";
        return false;
    }

    TlsSocket socket;
    if (!openSession(socket, o, error))
        return false;
    Reply reply;

    if (!exchange(socket, "MAIL FROM:<" + from + ">", reply, error))
        return false;
    if (reply.code != 250) {
        error = "Remitente rechazado: " + reply.text();
        return false;
    }
    for (const std::string& r : recipients) {
        if (!exchange(socket, "RCPT TO:<" + r + ">", reply, error))
            return false;
        if (reply.code != 250 && reply.code != 251) {
            error = "Destinatario rechazado (" + r + "): " + reply.text();
            return false;
        }
    }
    if (!exchange(socket, "DATA", reply, error))
        return false;
    if (reply.code != 354) {
        error = "DATA rechazado: " + reply.text();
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
        error = "No se pudo enviar el mensaje";
        return false;
    }
    if (!readReply(socket, reply, error))
        return false;
    if (reply.code != 250) {
        error = "El servidor rechazo el mensaje: " + reply.text();
        return false;
    }
    std::string ignored;
    exchange(socket, "QUIT", reply, ignored);
    return true;
}

} // namespace mailcore
