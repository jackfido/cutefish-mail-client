// Mensajes de ayuda segun el proveedor cuando falla la autenticacion.
#pragma once

#include <algorithm>
#include <cctype>
#include <string>

#include "i18n.h"

namespace mailcore {

inline std::string authenticationHint(std::string host)
{
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    auto has = [&](const char* part) { return host.find(part) != std::string::npos; };
    if (has("gmail") || has("google"))
        return tr("Gmail requires an app password (which needs two-step verification) and IMAP enabled in your Gmail settings.");
    if (has("outlook") || has("office365") || has("hotmail") || has("live.com"))
        return tr("Microsoft disabled password sign-in for IMAP/SMTP on Outlook.com and Microsoft 365: it requires OAuth2, which this version does not support yet.");
    if (has("yahoo") || has("mail.me.com") || has("icloud"))
        return tr("This provider requires an app-specific password, not your regular account password.");
    return tr("Check the username and password (some servers expect the username without @domain).");
}

} // namespace mailcore
