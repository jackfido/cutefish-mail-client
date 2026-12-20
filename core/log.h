// Registro de diagnostico. Escribe en ~/.local/state/cutefish/mail/mail.log
// (y en stderr con --debug). Nunca registra contrasenas.
#pragma once

#include <string>

namespace mailcore {

void setDebug(bool enabled);
std::string logFilePath();
void logLine(const std::string& category, const std::string& message);

} // namespace mailcore
