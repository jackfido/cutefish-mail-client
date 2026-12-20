// Prueba del puente GLib <-> EventLoop usando el EventLoop real del toolkit.
#include <chrono>
#include <glib-unix.h>
#include <unistd.h>
#include <cstdio>
#include "glib_bridge.h"

using namespace cutefish::base;

static int timeouts = 0, idles = 0, fdHits = 0, nested = 0;

int main()
{
    EventLoop loop;
    mail::GLibBridge bridge(loop);

    g_timeout_add(30, [](gpointer) -> gboolean { return ++timeouts < 5 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE; }, nullptr);
    g_idle_add([](gpointer) -> gboolean { ++idles; return G_SOURCE_REMOVE; }, nullptr);

    int pipefd[2];
    if (pipe(pipefd) != 0) return 2;
    g_unix_fd_add(pipefd[0], G_IO_IN, [](gint fd, GIOCondition, gpointer) -> gboolean {
        char c; if (read(fd, &c, 1) == 1) ++fdHits; return G_SOURCE_CONTINUE; }, nullptr);

    // algo externo escribe en la tuberia mas tarde; el bucle debe despertar por el fd
    loop.startTimer(std::chrono::milliseconds(80), false, [&] { (void)!write(pipefd[1], "x", 1); });
    loop.startTimer(std::chrono::milliseconds(120), false, [&] { (void)!write(pipefd[1], "y", 1); });
    // una fuente GLib creada desde un callback GLib (anidada)
    g_timeout_add(60, [](gpointer) -> gboolean {
        g_timeout_add(20, [](gpointer) -> gboolean { ++nested; return G_SOURCE_REMOVE; }, nullptr);
        return G_SOURCE_REMOVE; }, nullptr);
    loop.startTimer(std::chrono::milliseconds(400), false, [&] { loop.quit(0); });

    loop.run();
    std::printf("timeouts=%d idles=%d fdHits=%d nested=%d\n", timeouts, idles, fdHits, nested);
    const bool ok = timeouts == 5 && idles == 1 && fdHits == 2 && nested == 1;
    std::printf(ok ? "GLIB BRIDGE OK\n" : "GLIB BRIDGE FALLO\n");
    return ok ? 0 : 1;
}
