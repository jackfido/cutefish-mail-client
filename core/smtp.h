// Envio SMTP (RFC 5321) con STARTTLS / TLS y AUTH PLAIN/LOGIN.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "net.h"

namespace mailcore {

struct SmtpOptions
{
    std::string host;
    uint16_t port = 587;
    Security security = Security::StartTls;
    bool acceptInvalidCertificate = false;
    bool allowPlaintextLogin = false; // solo para pruebas locales
    std::string username;
    std::string password;
    std::string clientName = "localhost"; // nombre para EHLO
};

// Comprueba host, TLS y credenciales sin enviar nada.
bool smtpCheck(const SmtpOptions& options, std::string& error);

// Entrega un mensaje ya construido (CRLF). `recipients` incluye To, Cc y Bcc.
bool smtpSend(const SmtpOptions& options, const std::string& envelopeFrom,
              const std::vector<std::string>& recipients, const std::string& rawMessage,
              std::string& error);

} // namespace mailcore
