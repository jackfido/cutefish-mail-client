// Orquestacion: hilo de trabajo que habla IMAP/SMTP y mantiene la cache.
// Las operaciones son asincronas; los callbacks se ejecutan en el hilo de la
// UI mediante la funcion `post` que entrega la aplicacion.
#pragma once

#include <cstdint>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ctime>
#include <queue>
#include <set>
#include <string>
#include <thread>

#include "account.h"
#include "database.h"
#include "imap.h"
#include "mime.h"
#include "smtp.h"

namespace mailcore {

class MailService
{
public:
    using Post = std::function<void(std::function<void()>)>;
    using Done = std::function<void(bool ok, const std::string& message)>;

    MailService(Database& database, AccountStore& accounts, SecretStore& secrets, Post post);
    ~MailService();
    MailService(const MailService&) = delete;
    MailService& operator=(const MailService&) = delete;

    void syncFolders(const std::string& accountId, Done done);
    void syncFolder(const std::string& accountId, const std::string& folder, Done done);
    void fetchBody(int64_t messageId, Done done);                       // deja el cuerpo en la base
    void setFlag(int64_t messageId, MessageFlag flag, bool on, Done done);
    void deleteMessage(int64_t messageId, Done done);                   // papelera, o definitivo si ya esta en ella
    void send(const std::string& accountId, OutgoingMessage message, Done done);
    void saveAttachment(int64_t messageId, int index, const std::string& path, Done done);
    void testConnection(Account account, std::string password, Done done);
    void forgetAccount(const std::string& accountId);                   // cierra su sesion

private:
    struct Session
    {
        ImapClient client;
    };

    void enqueue(std::function<void()> task);
    void run();
    void finish(Done done, bool ok, std::string message);

    // Ejecuta `operation` con una sesion IMAP valida (reconecta una vez si se cayo).
    bool withSession(const std::string& accountId, std::string& error,
                     const std::function<bool(ImapClient&, const Account&, std::string&)>& operation);
    bool connectSession(const Account& account, ImapClient& client, std::string& error);
    bool selectFolder(ImapClient& client, const std::string& folder, SelectInfo& info, std::string& error);
    bool doSyncFolder(ImapClient& client, const Account& account, const std::string& folder, std::string& error);
    std::string folderForRole(const std::string& accountId, FolderRole role);
    bool isPop(const std::string& accountId) const;
    bool popSync(const Account& account, std::string& error);

    Database& m_db;
    AccountStore& m_accounts;
    SecretStore& m_secrets;
    Post m_post;

    std::map<std::string, std::unique_ptr<Session>> m_sessions; // solo el hilo de trabajo
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::queue<std::function<void()>> m_queue;
    bool m_stop = false;
    std::thread m_thread;
};

} // namespace mailcore
