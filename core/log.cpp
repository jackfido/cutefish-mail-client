#include "log.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>

namespace mailcore {

namespace {
std::mutex g_mutex;
bool g_debug = false;
FILE* g_file = nullptr;
bool g_opened = false;

void openIfNeeded()
{
    if (g_opened)
        return;
    g_opened = true;
    const std::string path = logFilePath();
    for (size_t pos = path.find('/', 1); pos != std::string::npos; pos = path.find('/', pos + 1))
        mkdir(path.substr(0, pos).c_str(), 0700);
    // se recorta si crece demasiado
    struct stat st{};
    if (stat(path.c_str(), &st) == 0 && st.st_size > 2 * 1024 * 1024)
        std::remove(path.c_str());
    g_file = std::fopen(path.c_str(), "a");
    if (g_file)
        chmod(path.c_str(), 0600);
}
} // namespace

void setDebug(bool enabled) { g_debug = enabled; }

std::string logFilePath()
{
    const char* xdg = std::getenv("XDG_STATE_HOME");
    std::string base;
    if (xdg && *xdg)
        base = xdg;
    else if (const char* home = std::getenv("HOME"))
        base = std::string(home) + "/.local/state";
    else
        base = ".";
    return base + "/cutefish/mail/mail.log";
}

void logLine(const std::string& category, const std::string& message)
{
    std::lock_guard lock(g_mutex);
    openIfNeeded();
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
    if (g_file) {
        std::fprintf(g_file, "%s [%s] %s\n", stamp, category.c_str(), message.c_str());
        std::fflush(g_file);
    }
    if (g_debug)
        std::fprintf(stderr, "%s [%s] %s\n", stamp, category.c_str(), message.c_str());
}

} // namespace mailcore
