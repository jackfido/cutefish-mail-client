#include "relaunch.h"

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <spawn.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "i18n.h"
#include "log.h"

extern char** environ;

namespace mailcore {

bool relaunchCurrentProcess(const std::vector<std::string>& arguments, std::string& error)
{
    char path[4096];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length <= 0) {
        error = tr("Could not locate the running program");
        return false;
    }
    std::string exe(path, size_t(length));
    const std::string deleted = " (deleted)"; // el binario se reemplazo al actualizar
    if (exe.size() > deleted.size() && exe.compare(exe.size() - deleted.size(), deleted.size(), deleted) == 0)
        exe.resize(exe.size() - deleted.size());

    std::vector<std::string> storage{exe};
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (std::string& s : storage)
        argv.push_back(s.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#else
    // glibc antigua: cerrar uno por uno los descriptores abiertos (>= 3)
    if (DIR* dir = opendir("/proc/self/fd")) {
        const int self = dirfd(dir);
        while (const dirent* entry = readdir(dir)) {
            const int fd = std::atoi(entry->d_name);
            if (fd >= 3 && fd != self)
                posix_spawn_file_actions_addclose(&actions, fd);
        }
        closedir(dir);
    }
#endif
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, exe.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (rc != 0) {
        error = tr("Could not restart: %1", {std::strerror(rc)});
        logLine("relaunch", error);
        return false;
    }
    logLine("relaunch", "started a new instance (pid " + std::to_string(pid) + ")");
    return true;
}

} // namespace mailcore
