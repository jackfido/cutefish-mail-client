#include "log.h"

#include <algorithm>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <cstring>
#include <exception>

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

// --- diagnostico de fallos -----------------------------------------------------------------
namespace mailcore {
namespace {

int g_crashFd = -1;

void writeAll(int fd, const char* text)
{
    if (fd >= 0)
        (void)!::write(fd, text, std::strlen(text));
}

void dumpTrace(const char* title, const char* detail)
{
    void* frames[64];
    const int count = backtrace(frames, 64);
    for (const int fd : {2, g_crashFd}) {
        if (fd < 0)
            continue;
        writeAll(fd, "\n=== cutefish-mail: ");
        writeAll(fd, title);
        if (detail && *detail) {
            writeAll(fd, " (");
            writeAll(fd, detail);
            writeAll(fd, ")");
        }
        writeAll(fd, " ===\nPila de llamadas (la mas reciente arriba):\n");
        backtrace_symbols_fd(frames, count, fd);
        writeAll(fd, "=== fin de la pila; adjunta esto al reportar el fallo ===\n");
    }
}

void onTerminate()
{
    // Una excepcion sin capturar llega aqui SIN desenrollar la pila: el rastreo senala el sitio del throw.
    char what[200] = "";
    try {
        if (std::current_exception())
            std::rethrow_exception(std::current_exception());
    } catch (const std::exception& e) {
        std::snprintf(what, sizeof(what), "%s", e.what());
    } catch (...) {
        std::snprintf(what, sizeof(what), "excepcion desconocida");
    }
    dumpTrace("excepcion no capturada", what);
    std::signal(SIGABRT, SIG_DFL);
    std::abort();
}

void onSignal(int sig)
{
    dumpTrace("senal fatal", sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGFPE ? "SIGFPE"
                                                         : sig == SIGBUS ? "SIGBUS" : "senal");
    std::signal(sig, SIG_DFL);
    ::raise(sig);
}

} // namespace

void installCrashHandler()
{
    const std::string path = logFilePath();
    logLine("inicio", "cutefish-mail arrancado"); // crea la carpeta y el archivo
    g_crashFd = ::open(path.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);
    void* warm[4];
    backtrace(warm, 4); // precarga libgcc: tras un bad_alloc ya no se podria
    std::set_terminate(onTerminate);
    for (const int sig : {SIGSEGV, SIGABRT, SIGFPE, SIGBUS})
        std::signal(sig, onSignal);
}

} // namespace mailcore
