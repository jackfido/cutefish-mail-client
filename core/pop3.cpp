#include "pop3.h"

#include <utility>
#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "hints.h"
#include "log.h"

namespace mailcore {

namespace {
constexpr size_t kMaxMessage = 64 * 1024 * 1024;

bool isOk(const std::string& status) { return status.rfind("+OK", 0) == 0; }

std::string upper(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    return s;
}
} // namespace

bool Pop3Client::command(const std::string& text, std::string& status, std::string& error, bool secret)
{
    logLine("pop3", "> " + (secret ? std::string("****") : text.substr(0, 100)));
    if (!m_socket.writeAll(text + "\r\n")) {
        error = "No se pudo enviar el comando POP3";
        return false;
    }
    if (!m_socket.readLine(status)) {
        error = "Se perdio la conexion con el servidor POP3";
        logLine("pop3", "< " + error);
        return false;
    }
    logLine("pop3", "< " + status.substr(0, 120));
    return true;
}

// Cuerpo de una respuesta multilinea: termina en "." y las lineas que empiezan por "." se escapan con otro ".".
bool Pop3Client::readMultiline(std::string& out, size_t limit, std::string& error)
{
    out.clear();
    std::string line;
    for (;;) {
        if (!m_socket.readLine(line)) {
            error = "Se perdio la conexion con el servidor POP3";
            return false;
        }
        if (line == ".")
            return true;
        if (!line.empty() && line[0] == '.')
            line.erase(0, 1);
        out += line;
        out += "\r\n";
        if (out.size() > limit) {
            error = "El mensaje supera el limite de " + std::to_string(limit / (1024 * 1024)) + " MB";
            return false;
        }
    }
}

bool Pop3Client::readCapabilities()
{
    std::string status, error, body;
    if (!command("CAPA", status, error) || !isOk(status))
        return false; // CAPA es opcional
    if (!readMultiline(body, 64 * 1024, error))
        return false;
    m_uidl = upper(body).find("UIDL") != std::string::npos;
    return true;
}

bool Pop3Client::connect(const Pop3Options& options, std::string& error)
{
    m_host = options.host;
    m_uidl = true;
    if (!m_socket.connect(options.host, options.port, options.security, options.acceptInvalidCertificate, error))
        return false;
    std::string greeting;
    if (!m_socket.readLine(greeting)) {
        error = "El servidor no envio saludo POP3. Comprueba el puerto y el tipo de seguridad "
                "(995 = SSL/TLS, 110 = STARTTLS).";
        m_socket.close();
        return false;
    }
    logLine("pop3", "< " + greeting.substr(0, 120));
    if (!isOk(greeting)) {
        if (greeting.rfind("* OK", 0) == 0)
            error = "Ese puerto es de IMAP, no de POP3. Para POP3 usa 995 (SSL/TLS) o 110 (STARTTLS), "
                    "o cambia el protocolo a IMAP.";
        else if (greeting.rfind("220", 0) == 0)
            error = "Ese puerto es de SMTP (envio), no de POP3. Para recibir por POP3 usa 995 o 110.";
        else
            error = "Respuesta inesperada del servidor POP3: \"" + greeting.substr(0, 80)
                    + "\". Comprueba que el puerto y el tipo de seguridad coinciden (995 = SSL/TLS, 110 = STARTTLS).";
        logLine("pop3", error);
        m_socket.close();
        return false;
    }

    readCapabilities();

    if (options.security == Security::StartTls) {
        std::string status;
        if (!command("STLS", status, error))
            return false;
        if (!isOk(status)) {
            error = "El servidor POP3 no soporta STLS (" + status + "). Prueba con el puerto 995 y SSL/TLS.";
            m_socket.close();
            return false;
        }
        if (!m_socket.startTls(error))
            return false;
        readCapabilities();
    }
    if (!m_socket.isEncrypted() && !options.allowPlaintextLogin) {
        error = "La conexion no esta cifrada; se rechazo enviar la contrasena";
        m_socket.close();
        return false;
    }
    return true;
}

bool Pop3Client::login(const std::string& user, const std::string& password, std::string& error)
{
    std::string status;
    if (!command("USER " + user, status, error))
        return false;
    if (!isOk(status)) {
        error = "El servidor POP3 rechazo el usuario (" + status + "). " + authenticationHint(m_host);
        return false;
    }
    if (!command("PASS " + password, status, error, true))
        return false;
    if (!isOk(status)) {
        error = "Autenticacion POP3 rechazada (" + status + "). " + authenticationHint(m_host)
                + " Algunos proveedores exigen activar el acceso POP en la configuracion de la cuenta.";
        return false;
    }
    return true;
}

bool Pop3Client::list(std::vector<Pop3Entry>& out, std::string& error)
{
    out.clear();
    std::string status, body;
    if (!command("LIST", status, error))
        return false;
    if (!isOk(status)) {
        error = "LIST fallo: " + status;
        return false;
    }
    if (!readMultiline(body, 16 * 1024 * 1024, error))
        return false;
    {
        size_t pos = 0;
        while (pos < body.size()) {
            const size_t eol = body.find("\r\n", pos);
            const std::string line = body.substr(pos, eol - pos);
            pos = eol == std::string::npos ? body.size() : eol + 2;
            Pop3Entry e;
            e.number = std::atoi(line.c_str());
            const size_t sp = line.find(' ');
            e.size = sp == std::string::npos ? 0 : size_t(std::strtoull(line.c_str() + sp + 1, nullptr, 10));
            if (e.number > 0)
                out.push_back(std::move(e));
        }
    }
    if (!m_uidl)
        return true;
    if (!command("UIDL", status, error))
        return false;
    if (!isOk(status)) {
        m_uidl = false; // sin UIDL no se puede saber que ya se descargo
        logLine("pop3", "el servidor no soporta UIDL");
        return true;
    }
    if (!readMultiline(body, 16 * 1024 * 1024, error))
        return false;
    size_t pos = 0;
    while (pos < body.size()) {
        const size_t eol = body.find("\r\n", pos);
        const std::string line = body.substr(pos, eol - pos);
        pos = eol == std::string::npos ? body.size() : eol + 2;
        const int number = std::atoi(line.c_str());
        const size_t sp = line.find(' ');
        if (sp == std::string::npos)
            continue;
        for (Pop3Entry& e : out)
            if (e.number == number)
                e.uidl = line.substr(sp + 1);
    }
    return true;
}

bool Pop3Client::retrieve(int number, std::string& raw, std::string& error)
{
    std::string status;
    if (!command("RETR " + std::to_string(number), status, error))
        return false;
    if (!isOk(status)) {
        error = "RETR fallo: " + status;
        return false;
    }
    return readMultiline(raw, kMaxMessage, error);
}

bool Pop3Client::remove(int number, std::string& error)
{
    std::string status;
    if (!command("DELE " + std::to_string(number), status, error))
        return false;
    if (!isOk(status)) {
        error = "DELE fallo: " + status;
        return false;
    }
    return true;
}

bool Pop3Client::quit(std::string& error)
{
    std::string status;
    const bool ok = command("QUIT", status, error) && isOk(status);
    if (!ok && error.empty())
        error = "El servidor no confirmo la salida (los borrados pueden no haberse aplicado): " + status;
    m_socket.close();
    return ok;
}

} // namespace mailcore
