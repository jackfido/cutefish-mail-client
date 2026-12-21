// Traduccion de la interfaz y de los mensajes de error.
//
// Las cadenas fuente estan en INGLES y se envuelven con tr("..."). El catalogo de cada
// idioma (i18n_es.cpp, ...) mapea el ingles a ese idioma; si falta una entrada se muestra
// el ingles. Los marcadores %1, %2... se sustituyen con los argumentos, de modo que el
// orden de las palabras puede cambiar entre idiomas.
//
// El idioma se elige al arrancar (ajustes) y no cambia mientras la aplicacion corre.
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

namespace mailcore {

enum class Language { English, Spanish };

namespace i18n {

Language language();
void setLanguage(Language language);

const char* code(Language language);                       // "en", "es"
std::string nativeName(Language language);                 // "English", "Español"
Language fromCode(const std::string& code, Language fallback = Language::English);
std::vector<Language> available();

// Ajustes de la aplicacion (~/.config/cutefish/mail/settings.conf).
// Idioma por omision: ingles.
Language loadSavedLanguage(const std::string& path = {});
bool saveLanguage(Language language, std::string& error, const std::string& path = {});

} // namespace i18n

std::string tr(const char* english);
std::string tr(const char* english, std::initializer_list<std::string> args);

namespace i18n {
// Entradas de un catalogo: {ingles, traduccion}. Las define cada i18n_<idioma>.cpp.
struct Entry
{
    const char* english;
    const char* translated;
};
const Entry* spanishCatalog(size_t& count);
} // namespace i18n

} // namespace mailcore
