// Prepara el HTML de un correo para mostrarlo de forma segura en un visor web.
// Contenido no confiable: sin scripts, sin recursos remotos (a menos que el
// usuario lo permita) y sin navegacion automatica.
#pragma once

#include <string>

namespace mailcore {

struct HtmlDocument
{
    std::string html;               // documento completo, listo para cargar
    bool hasRemoteContent = false;  // el mensaje referencia imagenes/estilos remotos
};

// allowRemote=false bloquea imagenes y fuentes remotas (rastreadores incluidos).
HtmlDocument prepareHtml(const std::string& rawHtml, bool allowRemote);

} // namespace mailcore
