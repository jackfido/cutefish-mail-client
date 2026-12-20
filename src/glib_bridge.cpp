#include "glib_bridge.h"

#include <cstdint>
#include <sys/epoll.h>

#include <algorithm>

namespace mail {

GLibBridge::GLibBridge(::cutefish::base::EventLoop& loop)
    : m_loop(loop)
    , m_context(g_main_context_default())
{
    m_acquired = g_main_context_acquire(m_context);
    m_fds.resize(16);
    m_hook = m_loop.addPrepareHook([this] { arm(); });
}

GLibBridge::~GLibBridge()
{
    m_loop.removePrepareHook(m_hook);
    for (auto& [fd, watch] : m_watches)
        m_loop.unwatch(watch.id);
    if (m_timer)
        m_loop.stopTimer(m_timer);
    if (m_acquired)
        g_main_context_release(m_context);
}

void GLibBridge::iterate()
{
    // Acotado para no acaparar el bucle si una fuente se reactiva sola.
    for (int guard = 0; guard < 64 && g_main_context_iteration(m_context, FALSE); ++guard) {
    }
}

void GLibBridge::arm()
{
    iterate();

    gint priority = 0;
    g_main_context_prepare(m_context, &priority);
    gint timeoutMs = -1;
    gint count = g_main_context_query(m_context, priority, &timeoutMs, m_fds.data(), gint(m_fds.size()));
    if (count > gint(m_fds.size())) {
        m_fds.resize(size_t(count));
        count = g_main_context_query(m_context, priority, &timeoutMs, m_fds.data(), gint(m_fds.size()));
    }

    std::map<int, uint32_t> wanted;
    for (gint i = 0; i < count; ++i) {
        uint32_t events = 0;
        if (m_fds[size_t(i)].events & (G_IO_IN | G_IO_HUP | G_IO_ERR))
            events |= EPOLLIN;
        if (m_fds[size_t(i)].events & G_IO_OUT)
            events |= EPOLLOUT;
        if (m_fds[size_t(i)].events & G_IO_PRI)
            events |= EPOLLPRI;
        if (events)
            wanted[m_fds[size_t(i)].fd] |= events;
    }

    for (auto it = m_watches.begin(); it != m_watches.end();) {
        if (wanted.count(it->first)) {
            ++it;
        } else {
            m_loop.unwatch(it->second.id);
            it = m_watches.erase(it);
        }
    }
    for (const auto& [fd, events] : wanted) {
        const auto existing = m_watches.find(fd);
        if (existing != m_watches.end()) {
            if (existing->second.events != events) {
                m_loop.setWatchEvents(existing->second.id, events);
                existing->second.events = events;
            }
            continue;
        }
        const int id = m_loop.watch(fd, events, [this](uint32_t) { iterate(); });
        if (id)
            m_watches[fd] = {id, events};
    }

    if (timeoutMs < 0) {
        if (m_timer) {
            m_loop.stopTimer(m_timer);
            m_timer = 0;
        }
        return;
    }
    const auto interval = std::chrono::milliseconds(std::max(timeoutMs, 1));
    // Un temporizador de un solo disparo desaparece al sonar: si restart falla, se crea otro.
    if (!m_timer || !m_loop.restartTimer(m_timer, interval))
        m_timer = m_loop.startTimer(interval, false, [this] { m_timer = 0; iterate(); });
}

} // namespace mail
