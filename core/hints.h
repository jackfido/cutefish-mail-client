// Mensajes de ayuda segun el proveedor cuando falla la autenticacion.
#pragma once

#include <cctype>
#include <algorithm>
#include <string>

namespace mailcore {

inline std::string authenticationHint(std::string host)
{
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    auto has = [&](const char* part) { return host.find(part) != std::string::npos; };
    if (has("gmail") || has("google"))
        return "Gmail exige una contrasena de aplicacion (requiere verificacion en dos pasos) y que IMAP este "
               "activado en la configuracion de Gmail.";
    if (has("outlook") || has("office365") || has("hotmail") || has("live.com"))
        return "Microsoft desactivo el inicio de sesion con contrasena para IMAP/SMTP en Outlook.com y Microsoft 365: "
               "requiere OAuth2, que esta version aun no soporta.";
    if (has("yahoo") || has("mail.me.com") || has("icloud"))
        return "Este proveedor exige una contrasena especifica de aplicacion, no la contrasena normal de la cuenta.";
    return "Comprueba el usuario y la contrasena (algunos servidores piden el usuario sin @dominio).";
}

} // namespace mailcore
