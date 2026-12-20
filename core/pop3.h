// Cliente POP3 (RFC 1939) con STLS (RFC 2595), CAPA y UIDL (RFC 2449).
// Sesiones cortas: conectar, descargar, salir (QUIT confirma los DELE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "net.h"

namespace mailcore {

struct Pop3Options
{
    std::string host;
    uint16_t port = 995;
    Security security = Security::Tls;
    bool acceptInvalidCertificate = false;
    bool allowPlaintextLogin = false; // solo para pruebas locales
};

struct Pop3Entry
{
    int number = 0;      // numero de mensaje en esta sesion
    std::string uidl;    // identificador estable; vacio si el servidor no soporta UIDL
    size_t size = 0;
};

class Pop3Client
{
public:
    bool connect(const Pop3Options& options, std::string& error);
    bool login(const std::string& user, const std::string& password, std::string& error);
    bool list(std::vector<Pop3Entry>& out, std::string& error);
    bool retrieve(int number, std::string& raw, std::string& error);
    bool remove(int number, std::string& error); // se confirma con quit()
    bool quit(std::string& error);
    bool supportsUidl() const { return m_uidl; }

private:
    bool command(const std::string& text, std::string& status, std::string& error, bool secret = false);
    bool readMultiline(std::string& out, size_t limit, std::string& error);
    bool readCapabilities();

    TlsSocket m_socket;
    std::string m_host;
    bool m_uidl = true;
};

} // namespace mailcore
