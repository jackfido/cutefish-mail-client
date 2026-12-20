// Integra el contexto principal de GLib en el EventLoop del toolkit.
// WebKit (WPE) corre sobre GLib y exige el hilo principal, asi que el bucle de
// la aplicacion debe atender tambien los descriptores y temporizadores de GLib.
#pragma once

#include <cstdint>
#include <glib.h>

#include <chrono>
#include <map>
#include <vector>

#include "base/event_loop.h"

namespace mail {

class GLibBridge
{
public:
    explicit GLibBridge(::cutefish::base::EventLoop& loop);
    ~GLibBridge();
    GLibBridge(const GLibBridge&) = delete;
    GLibBridge& operator=(const GLibBridge&) = delete;

    // Atiende todo lo que GLib tenga listo ahora mismo (acotado).
    void iterate();

private:
    struct Watch
    {
        int id = 0;
        uint32_t events = 0;
    };

    void arm(); // antes de que el bucle se bloquee: registra fds y temporizador

    ::cutefish::base::EventLoop& m_loop;
    GMainContext* m_context;
    bool m_acquired = false;
    int m_hook = 0;
    int m_timer = 0;
    std::vector<GPollFD> m_fds;
    std::map<int, Watch> m_watches;
};

} // namespace mail
