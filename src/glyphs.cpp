// Glifos de la interfaz: iconos monocromos de trazo (estilo SF Symbols de macOS), 24x24, que el
// toolkit tine con el color del tema (claro/oscuro, deshabilitado, seleccionado).
// El tema de iconos de Cutefish no trae los de correo (responder, reenviar, enviar, adjunto...),
// asi que se dibujan aqui y van dentro del ejecutable.
#include "glyphs.h"

#include <string>

#include "ui/icon.h"

namespace mail {

namespace {

struct Glyph
{
    const char* name;
    const char* body;
};

// Una entrada por linea: {"nombre", R"svg(...)svg"}. tools/check_glyphs.py las lee para verificarlas.
const Glyph kGlyphs[] = {
    {"mail-compose", R"svg(<path d="M11 4H6a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5"/><path d="M18.3 3.7a1.9 1.9 0 0 1 2.7 2.7L12 15.4l-3.7.9.9-3.7z"/>)svg"},
    {"mail-refresh", R"svg(<path d="M20 12a8 8 0 1 1-2.6-5.9"/><path d="M20 4.5V9h-4.5"/>)svg"},
    {"mail-reply", R"svg(<path d="M9.5 6 4 11.5 9.5 17"/><path d="M4 11.5h8.5A7.5 7.5 0 0 1 20 19"/>)svg"},
    {"mail-reply-all", R"svg(<path d="M7.5 6 2 11.5 7.5 17"/><path d="M12.5 6 7 11.5l5.5 5.5"/><path d="M7 11.5h7A7 7 0 0 1 21 19"/>)svg"},
    {"mail-forward", R"svg(<path d="M14.5 6 20 11.5 14.5 17"/><path d="M20 11.5h-8.5A7.5 7.5 0 0 0 4 19"/>)svg"},
    {"mail-send", R"svg(<path d="M21 3 3 10.4l6.8 3 3 6.8z"/><path d="M21 3 9.8 13.4"/>)svg"},
    {"mail-attach", R"svg(<path d="M20 11.2 12.4 18.8a4.6 4.6 0 0 1-6.5-6.5l8-8a3.1 3.1 0 0 1 4.4 4.4l-8 8a1.6 1.6 0 0 1-2.2-2.2l7.2-7.2"/>)svg"},
    {"mail-flag", R"svg(<path d="M5.5 21V4"/><path d="M5.5 4.5h12l-2.5 4 2.5 4h-12"/>)svg"},
    {"mail-flag-fill", R"svg(<path d="M5.5 21V4"/><path d="M5.5 4.5h12l-2.5 4 2.5 4h-12z" fill="currentColor"/>)svg"},
    {"mail-trash", R"svg(<path d="M4 7h16"/><path d="M9 7V4.5h6V7"/><path d="M6 7l1 13h10l1-13"/><path d="M10 11v5.5M14 11v5.5"/>)svg"},
    {"mail-inbox", R"svg(<path d="M3 13.5 6 5.5h12l3 8V19a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1z"/><path d="M3 13.5h5.2l1 2.8h5.6l1-2.8H21"/>)svg"},
    {"mail-drafts", R"svg(<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/><path d="M9 13h6M9 17h4"/>)svg"},
    {"mail-junk", R"svg(<circle cx="12" cy="12" r="9"/><path d="M5.6 5.6l12.8 12.8"/>)svg"},
    {"mail-archive", R"svg(<rect x="3" y="4" width="18" height="4.5" rx="1"/><path d="M5 8.5V19a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1V8.5"/><path d="M10 12.5h4"/>)svg"},
    {"mail-folder", R"svg(<path d="M3 7a2 2 0 0 1 2-2h4l2 2.2h8a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)svg"},
    {"mail-envelope", R"svg(<rect x="3" y="5" width="18" height="14" rx="2"/><path d="M3.5 7 12 13l8.5-6"/>)svg"},
    {"mail-envelope-open", R"svg(<path d="M3 10 12 4l9 6v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/><path d="M3.5 10.5 12 16l8.5-5.5"/>)svg"},
    {"mail-close", R"svg(<path d="M6 6l12 12M18 6 6 18"/>)svg"},
    {"mail-save", R"svg(<path d="M6 3h10l4 4v12a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z"/><path d="M8 3v5h7V3"/><path d="M7 21v-7h10v7"/>)svg"},
    {"mail-text", R"svg(<path d="M4 6.5h16M4 11h16M4 15.5h10M4 20h12"/>)svg"},
    {"mail-code", R"svg(<path d="M9 7 4 12l5 5"/><path d="M15 7l5 5-5 5"/>)svg"},
    {"mail-image", R"svg(<rect x="3" y="4" width="18" height="16" rx="2"/><circle cx="9" cy="10" r="1.6"/><path d="M21 16.5 16 11 7.5 20"/>)svg"},
    {"mail-plug", R"svg(<path d="M9 3v5M15 3v5"/><path d="M6 8h12v3a6 6 0 0 1-12 0z"/><path d="M12 17v4"/>)svg"},
    {"mail-download", R"svg(<path d="M12 4v11"/><path d="M7 11l5 5 5-5"/><path d="M5 20h14"/>)svg"},
    {"mail-globe", R"svg(<circle cx="12" cy="12" r="9"/><path d="M3 12h18"/><path d="M12 3a14 14 0 0 1 0 18 14 14 0 0 1 0-18z"/>)svg"},
};

} // namespace

void registerGlyphs()
{
    for (const Glyph& g : kGlyphs) {
        const std::string svg = std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none">)")
                                + R"(<g stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">)"
                                + g.body + "</g></svg>";
        ::cutefish::ui::Icon::registerGlyph(g.name, svg);
    }
}

} // namespace mail
