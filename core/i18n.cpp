#include "i18n.h"

#include <sys/stat.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace mailcore {

namespace {

std::atomic<int> g_language{int(Language::English)}; // por omision, ingles

using Catalog = std::unordered_map<std::string_view, const char*>;

const Catalog& spanish()
{
    static const Catalog catalog = [] {
        Catalog c;
        size_t count = 0;
        const i18n::Entry* entries = i18n::spanishCatalog(count);
        c.reserve(count);
        for (size_t i = 0; i < count; ++i)
            c.emplace(entries[i].english, entries[i].translated);
        return c;
    }();
    return catalog;
}

std::string defaultSettingsPath()
{
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::string base;
    if (xdg && *xdg)
        base = xdg;
    else if (const char* home = std::getenv("HOME"))
        base = std::string(home) + "/.config";
    else
        base = ".";
    return base + "/cutefish/mail/settings.conf";
}

} // namespace

std::string tr(const char* english)
{
    if (Language(g_language.load()) == Language::Spanish) {
        const Catalog& c = spanish();
        const auto it = c.find(english);
        if (it != c.end())
            return it->second;
    }
    return english;
}

std::string tr(const char* english, std::initializer_list<std::string> args)
{
    const std::string pattern = tr(english);
    std::string out;
    out.reserve(pattern.size() + 32);
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() && pattern[i + 1] >= '1' && pattern[i + 1] <= '9') {
            const size_t index = size_t(pattern[i + 1] - '1');
            if (index < args.size())
                out += *(args.begin() + long(index));
            ++i;
        } else {
            out += pattern[i];
        }
    }
    return out;
}

namespace i18n {

Language language() { return Language(g_language.load()); }
void setLanguage(Language l) { g_language.store(int(l)); }

const char* code(Language l) { return l == Language::Spanish ? "es" : "en"; }

std::string nativeName(Language l) { return l == Language::Spanish ? "Español" : "English"; }

Language fromCode(const std::string& c, Language fallback)
{
    if (c == "es")
        return Language::Spanish;
    if (c == "en")
        return Language::English;
    return fallback;
}

std::vector<Language> available() { return {Language::English, Language::Spanish}; }

Language loadSavedLanguage(const std::string& pathIn)
{
    const std::string path = pathIn.empty() ? defaultSettingsPath() : pathIn;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line))
        if (line.rfind("language=", 0) == 0)
            return fromCode(line.substr(9), Language::English);
    return Language::English;
}

bool saveLanguage(Language l, std::string& error, const std::string& pathIn)
{
    const std::string path = pathIn.empty() ? defaultSettingsPath() : pathIn;
    for (size_t pos = path.find('/', 1); pos != std::string::npos; pos = path.find('/', pos + 1))
        mkdir(path.substr(0, pos).c_str(), 0700);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << "language=" << code(l) << "\n";
        if (!out) {
            error = tr("Could not write %1", {tmp});
            return false;
        }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        error = tr("Could not replace %1", {path});
        return false;
    }
    return true;
}

} // namespace i18n
} // namespace mailcore
