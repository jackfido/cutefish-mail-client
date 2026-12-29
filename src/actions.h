// Acciones que comparten el menu principal, la barra de herramientas, el menu
// contextual y los atajos de teclado.
#pragma once

#include <functional>

namespace mail {

struct Actions
{
    std::function<void()> newMessage;
    std::function<void()> refresh;
    std::function<void()> reply;
    std::function<void()> replyAll;
    std::function<void()> forward;
    std::function<void()> toggleRead;
    std::function<void()> toggleFlagged;
    std::function<void()> remove;
    std::function<void()> addAccount;
    std::function<void()> editAccount;
    std::function<void()> openSettings;
    std::function<void()> quit;
    std::function<void()> about;
};

} // namespace mail
