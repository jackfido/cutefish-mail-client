// Reinicio de la aplicacion (p. ej. tras cambiar el idioma).
#pragma once

#include <string>
#include <vector>

namespace mailcore {

// Lanza otra instancia del mismo ejecutable con `arguments` (sin argv[0]). El proceso hijo NO hereda
// descriptores abiertos (>= 3): si heredara la conexion Wayland del padre, el compositor seguiria
// viendo viva la ventana vieja. El llamador debe terminar despues su propio proceso.
bool relaunchCurrentProcess(const std::vector<std::string>& arguments, std::string& error);

} // namespace mailcore
