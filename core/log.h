// Registro de diagnostico. Escribe en ~/.local/state/cutefish/mail/mail.log
// (y en stderr con --debug). Nunca registra contrasenas.
#pragma once

#include <string>

namespace mailcore {

void setDebug(bool enabled);
std::string logFilePath();
// Si la aplicacion termina por una excepcion no capturada (p. ej. std::bad_alloc) o una senal
// fatal (SIGSEGV, SIGABRT...), escribe la pila de llamadas en stderr y en el registro.
void installCrashHandler();

void logLine(const std::string& category, const std::string& message);

} // namespace mailcore
