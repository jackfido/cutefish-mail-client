// Errores de conexion perdida: el servicio los reconoce para reconectar, sin depender del idioma.
#pragma once

#include <string>

#include "i18n.h"

namespace mailcore {

inline std::string connectionLostMessage(const char* protocol)
{
    return tr("Connection to the %1 server was lost", {protocol});
}

inline std::string cannotSendMessage(const char* protocol)
{
    return tr("Could not send the %1 command", {protocol});
}

// Verdadero si `error` es una conexion perdida o un fallo al escribir en el socket (en cualquier idioma activo).
inline bool isConnectionLoss(const std::string& error)
{
    for (const char* protocol : {"IMAP", "POP3", "SMTP"}) {
        if (error.find(connectionLostMessage(protocol)) != std::string::npos
            || error.find(cannotSendMessage(protocol)) != std::string::npos)
            return true;
    }
    return false;
}

} // namespace mailcore
