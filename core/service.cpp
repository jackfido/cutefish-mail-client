#include "service.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>
#include <fstream>

#include "errors.h"
#include "i18n.h"
#include "log.h"
#include "pop3.h"

namespace mailcore {

namespace {

bool connectionLost(const std::string& error) { return isConnectionLoss(error); }

ImapOptions imapOptions(const Account& a)
{
    ImapOptions o;
    o.host = a.imapHost;
    o.port = a.imapPort;
    o.security = a.imapSecurity;
    o.acceptInvalidCertificate = a.acceptInvalidCertificate;
    o.allowPlaintextLogin = a.allowPlaintextLogin;
    return o;
}

SmtpOptions smtpOptions(const Account& a, const std::string& password)
{
    SmtpOptions o;
    o.host = a.smtpHost;
    o.port = a.smtpPort;
    o.security = a.smtpSecurity;
    o.acceptInvalidCertificate = a.acceptInvalidCertificate;
    o.allowPlaintextLogin = a.allowPlaintextLogin;
    o.username = a.username.empty() ? a.email : a.username;
    o.password = password;
    return o;
}

Pop3Options pop3Options(const Account& a)
{
    Pop3Options o;
    o.host = a.imapHost; // campos de "servidor de entrada"
    o.port = a.imapPort;
    o.security = a.imapSecurity;
    o.acceptInvalidCertificate = a.acceptInvalidCertificate;
    o.allowPlaintextLogin = a.allowPlaintextLogin;
    return o;
}

// POP3 solo tiene buzon de entrada: el resto de carpetas son locales.
constexpr const char* kPopInbox = "INBOX";
constexpr const char* kPopSent = "Enviados";
constexpr const char* kPopDrafts = "Borradores";
constexpr const char* kPopTrash = "Papelera";
constexpr size_t kPopBatch = 500; // mensajes por sincronizacion (los mas recientes primero)

std::vector<ImapFolder> popLocalFolders()
{
    std::vector<ImapFolder> folders(4);
    folders[0].path = kPopInbox;  folders[0].role = FolderRole::Inbox;
    folders[1].path = kPopSent;   folders[1].role = FolderRole::Sent;
    folders[2].path = kPopDrafts; folders[2].role = FolderRole::Drafts;
    folders[3].path = kPopTrash;  folders[3].role = FolderRole::Trash;
    return folders;
}

std::string domainOf(const std::string& email)
{
    const size_t at = email.find('@');
    return at == std::string::npos ? "localhost" : email.substr(at + 1);
}

} // namespace

MailService::MailService(Database& database, AccountStore& accounts, SecretStore& secrets, Post post)
    : m_db(database)
    , m_accounts(accounts)
    , m_secrets(secrets)
    , m_post(std::move(post))
{
    m_thread = std::thread([this] { run(); });
}

MailService::~MailService()
{
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    for (auto& [id, session] : m_sessions)
        session->client.logout();
}

void MailService::enqueue(std::function<void()> task)
{
    {
        std::lock_guard lock(m_mutex);
        m_queue.push(std::move(task));
    }
    m_wake.notify_one();
}

void MailService::run()
{
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_queue.empty())
                return; // m_stop
            task = std::move(m_queue.front());
            m_queue.pop();
        }
        task();
    }
}

void MailService::finish(Done done, bool ok, std::string message)
{
    if (!done)
        return;
    m_post([done = std::move(done), ok, message = std::move(message)] { done(ok, message); });
}

bool MailService::connectSession(const Account& account, ImapClient& client, std::string& error)
{
    const std::optional<std::string> password = m_secrets.lookup(account.id);
    if (!password) {
        error = tr("No password is saved for %1", {account.email});
        return false;
    }
    client.logout();
    if (!client.connect(imapOptions(account), error))
        return false;
    if (!client.login(account.username.empty() ? account.email : account.username, *password, error)) {
        client.logout();
        return false;
    }
    return true;
}

bool MailService::withSession(const std::string& accountId, std::string& error,
                              const std::function<bool(ImapClient&, const Account&, std::string&)>& operation)
{
    const std::optional<Account> account = m_accounts.find(accountId);
    if (!account) {
        error = tr("The account no longer exists");
        return false;
    }
    const Account copy = *account;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::unique_ptr<Session>& session = m_sessions[accountId];
        if (!session)
            session = std::make_unique<Session>();
        if (!session->client.isConnected() && !connectSession(copy, session->client, error))
            return false;
        error.clear();
        if (operation(session->client, copy, error))
            return true;
        if (attempt == 0 && connectionLost(error)) {
            session->client.logout();
            continue;
        }
        return false;
    }
    return false;
}

bool MailService::isPop(const std::string& accountId) const
{
    const std::optional<Account> account = m_accounts.find(accountId);
    return account && account->protocol == Protocol::Pop3;
}

// Descarga lo nuevo del buzon POP3 a la carpeta local de entrada.
bool MailService::popSync(const Account& account, std::string& error)
{
    const std::optional<std::string> password = m_secrets.lookup(account.id);
    if (!password) {
        error = tr("No password is saved for %1", {account.email});
        return false;
    }
    Pop3Client client;
    if (!client.connect(pop3Options(account), error))
        return false;
    if (!client.login(account.username.empty() ? account.email : account.username, *password, error)) {
        std::string ignored;
        client.quit(ignored);
        return false;
    }
    std::vector<Pop3Entry> entries;
    if (!client.list(entries, error)) {
        std::string ignored;
        client.quit(ignored);
        return false;
    }
    // Sin UIDL no hay forma de saber que ya se descargo: solo es seguro si se borra del servidor.
    if (!client.supportsUidl() && account.leaveOnServer) {
        error = tr("The POP3 server does not support UIDL, so it cannot keep a copy on the server without downloading "
                   "duplicates. Turn off \"Leave a copy of messages on the server\" or use IMAP.");
        std::string ignored;
        client.quit(ignored);
        return false;
    }

    const std::set<std::string> seen = m_db.popSeen(account.id);
    std::vector<const Pop3Entry*> fresh;
    for (const Pop3Entry& e : entries)
        if (e.uidl.empty() || !seen.count(e.uidl))
            fresh.push_back(&e);
    std::sort(fresh.begin(), fresh.end(), [](const Pop3Entry* a, const Pop3Entry* b) { return a->number > b->number; });
    if (fresh.size() > kPopBatch)
        fresh.resize(kPopBatch); // lo demas llega en las siguientes sincronizaciones
    logLine("pop3", std::to_string(entries.size()) + " messages on the server, " + std::to_string(fresh.size())
                        + " new");

    const int64_t now = int64_t(std::time(nullptr));
    bool failedAny = false;
    for (const Pop3Entry* e : fresh) {
        std::string raw, retrieveError;
        if (!client.retrieve(e->number, raw, retrieveError)) {
            if (isConnectionLoss(retrieveError)) {
                error = retrieveError;
                return false;
            }
            logLine("pop3", "message " + std::to_string(e->number) + " skipped: " + retrieveError);
            failedAny = true;
            continue;
        }
        m_db.insertLocalMessage(account.id, kPopInbox, raw, 0, now);
        if (!e->uidl.empty())
            m_db.markPopSeen(account.id, e->uidl);
        if (!account.leaveOnServer) {
            std::string deleteError;
            if (!client.remove(e->number, deleteError))
                logLine("pop3", deleteError);
        }
    }
    std::string quitError;
    if (!client.quit(quitError) && !account.leaveOnServer)
        logLine("pop3", quitError);
    if (failedAny)
        error = tr("Some messages could not be downloaded (check the log).");
    return true;
}

void MailService::forgetAccount(const std::string& accountId)
{
    enqueue([this, accountId] {
        const auto it = m_sessions.find(accountId);
        if (it != m_sessions.end()) {
            it->second->client.logout();
            m_sessions.erase(it);
        }
    });
}

bool MailService::selectFolder(ImapClient& client, const std::string& folder, SelectInfo& info, std::string& error)
{
    return client.select(folder, info, error);
}

std::string MailService::folderForRole(const std::string& accountId, FolderRole role)
{
    for (const FolderRow& f : m_db.folders(accountId))
        if (f.role == role)
            return f.path;
    return {};
}

void MailService::syncFolders(const std::string& accountId, Done done)
{
    enqueue([this, accountId, done = std::move(done)] {
        std::string error;
        if (const std::optional<Account> account = m_accounts.find(accountId);
            account && account->protocol == Protocol::Pop3) {
            m_db.replaceFolders(accountId, popLocalFolders());
            const bool ok = popSync(*account, error);
            finish(done, ok, error);
            return;
        }
        const bool ok = withSession(accountId, error, [&](ImapClient& client, const Account&, std::string& err) {
            std::vector<ImapFolder> folders;
            if (!client.listFolders(folders, err))
                return false;
            m_db.replaceFolders(accountId, folders);
            return true;
        });
        finish(done, ok, error);
    });
}

bool MailService::doSyncFolder(ImapClient& client, const Account& account, const std::string& folder,
                               std::string& error)
{
    SelectInfo info;
    if (!selectFolder(client, folder, info, error))
        return false;

    const uint32_t known = m_db.uidValidity(account.id, folder);
    if (known != 0 && known != info.uidValidity)
        m_db.clearFolder(account.id, folder); // los UIDs ya no valen
    m_db.setUidValidity(account.id, folder, info.uidValidity);

    // 1) conciliar flags y borrados dentro del rango conocido
    const std::map<uint32_t, int> cached = m_db.uidFlags(account.id, folder);
    if (!cached.empty()) {
        std::vector<std::pair<uint32_t, int>> server;
        if (!client.fetchFlags(cached.begin()->first, cached.rbegin()->first, server, error))
            return false;
        std::map<uint32_t, int> onServer(server.begin(), server.end());
        for (const auto& [uid, flags] : cached) {
            const auto it = onServer.find(uid);
            if (it == onServer.end())
                m_db.removeByUid(account.id, folder, uid);
            else if (it->second != flags)
                m_db.setFlagsByUid(account.id, folder, uid, it->second);
        }
    }

    // 2) traer lo nuevo
    const uint32_t last = m_db.maxUid(account.id, folder);
    std::vector<ImapHeaderInfo> headers;
    if (last == 0) {
        if (!client.fetchLatestHeaders(uint32_t(account.syncWindow), info.exists, headers, error))
            return false;
    } else if (info.uidNext == 0 || info.uidNext > last + 1) {
        if (!client.fetchHeaders(last + 1, 0, headers, error))
            return false;
    }
    for (const ImapHeaderInfo& h : headers)
        if (h.uid > last)
            m_db.upsertMessage(account.id, folder, h);
    
    // 3) Reparar mensajes guardados sin cabeceras (se veian como "(no subject)").
    const std::vector<uint32_t> missing = m_db.messagesWithoutHeaders(account.id, folder, 200);
    if (!missing.empty()) {
        logLine("imap", "repairing headers of " + std::to_string(missing.size()) + " messages in " + folder);
        std::string set;
        for (size_t i = 0; i < missing.size(); ++i)
            set += (i ? "," : "") + std::to_string(missing[i]);
        std::vector<ImapHeaderInfo> fixed;
        if (client.fetchHeaderSet(set, fixed, error)) {
            for (const ImapHeaderInfo& h : fixed)
                m_db.upsertMessage(account.id, folder, h);
        } else {
            error.clear(); // no es fatal: se reintenta en la proxima sincronizacion
        }
        // Si aun quedan, bajar el mensaje completo (limitado para no bloquear el sync).
        const std::vector<uint32_t> still = m_db.messagesWithoutHeaders(account.id, folder, 20);
        for (const uint32_t uid : still) {
            std::string raw, fetchError;
            if (!client.fetchRaw(uid, raw, fetchError)) {
                logLine("imap", "repair failed for UID " + std::to_string(uid) + ": " + fetchError);
                break;
            }
            m_db.repairHeadersFromMessage(account.id, folder, uid, raw);
        }
    }

    return true;
}

void MailService::syncFolder(const std::string& accountId, const std::string& folder, Done done)
{
    enqueue([this, accountId, folder, done = std::move(done)] {
        std::string error;
        if (isPop(accountId)) { // la descarga ya ocurrio en syncFolders; las demas carpetas son locales
            finish(done, true, {});
            return;
        }
        const bool ok = withSession(accountId, error, [&](ImapClient& client, const Account& account, std::string& err) {
            return doSyncFolder(client, account, folder, err);
        });
        finish(done, ok, error);
    });
}

void MailService::fetchBody(int64_t messageId, Done done)
{
    enqueue([this, messageId, done = std::move(done)] {
        MessageRow row;
        if (!m_db.message(messageId, row)) {
            finish(done, false, tr("The message no longer exists"));
            return;
        }
        std::string error;
        if (isPop(row.account)) {
            std::string raw;
            if (!m_db.rawMessage(messageId, raw)) {
                finish(done, false, tr("The message is not stored locally"));
                return;
            }
            m_db.storeBody(messageId, parseMessage(raw));
            finish(done, true, {});
            return;
        }
        const bool ok = withSession(row.account, error, [&](ImapClient& client, const Account&, std::string& err) {
            SelectInfo info;
            if (!selectFolder(client, row.folder, info, err))
                return false;
            std::string raw;
            if (!client.fetchRaw(row.uid, raw, err))
                return false;
            m_db.storeBody(messageId, parseMessage(raw));
            return true;
        });
        finish(done, ok, error);
    });
}

void MailService::setFlag(int64_t messageId, MessageFlag flag, bool on, Done done)
{
    enqueue([this, messageId, flag, on, done = std::move(done)] {
        MessageRow row;
        if (!m_db.message(messageId, row)) {
            finish(done, false, tr("The message no longer exists"));
            return;
        }
        std::string error;
        if (isPop(row.account)) { // POP3 no tiene banderas en el servidor: son locales
            m_db.setFlags(messageId, on ? (row.flags | flag) : (row.flags & ~int(flag)));
            finish(done, true, {});
            return;
        }
        const bool ok = withSession(row.account, error, [&](ImapClient& client, const Account&, std::string& err) {
            SelectInfo info;
            if (!selectFolder(client, row.folder, info, err))
                return false;
            if (!client.setFlag(row.uid, flag, on, err))
                return false;
            m_db.setFlags(messageId, on ? (row.flags | flag) : (row.flags & ~int(flag)));
            return true;
        });
        finish(done, ok, error);
    });
}

void MailService::deleteMessage(int64_t messageId, Done done)
{
    enqueue([this, messageId, done = std::move(done)] {
        MessageRow row;
        if (!m_db.message(messageId, row)) {
            finish(done, false, tr("The message no longer exists"));
            return;
        }
        const std::string trash = folderForRole(row.account, FolderRole::Trash);
        std::string error;
        if (isPop(row.account)) { // papelera local; el servidor no se toca (pop_seen evita volver a descargarlo)
            if (trash.empty() || row.folder == trash)
                m_db.removeMessage(messageId);
            else
                m_db.moveToFolder(messageId, trash);
            finish(done, true, {});
            return;
        }
        const bool ok = withSession(row.account, error, [&](ImapClient& client, const Account&, std::string& err) {
            SelectInfo info;
            if (!selectFolder(client, row.folder, info, err))
                return false;
            const bool permanent = trash.empty() || row.folder == trash;
            if (!(permanent ? client.deleteMessage(row.uid, err) : client.moveMessage(row.uid, trash, err)))
                return false;
            m_db.removeMessage(messageId);
            return true;
        });
        finish(done, ok, error);
    });
}

void MailService::send(const std::string& accountId, OutgoingMessage message, Done done)
{
    enqueue([this, accountId, message = std::move(message), done = std::move(done)]() mutable {
        const std::optional<Account> found = m_accounts.find(accountId);
        if (!found) {
            finish(done, false, tr("The account no longer exists"));
            return;
        }
        const Account account = *found;
        const std::optional<std::string> password = m_secrets.lookup(account.id);
        if (!password) {
            finish(done, false, tr("No password is saved for %1", {account.email}));
            return;
        }
        message.from = {account.displayName, account.email};

        std::vector<std::string> recipients;
        for (const auto* list : {&message.to, &message.cc, &message.bcc})
            for (const Address& a : *list)
                recipients.push_back(a.email);

        const std::string id = generateMessageId(domainOf(account.email));
        const std::string raw = buildMessage(message, id); // Bcc no va en las cabeceras

        std::string error;
        if (!smtpSend(smtpOptions(account, *password), account.email, recipients, raw, error)) {
            finish(done, false, error);
            return;
        }
        // Copia en "Enviados": si falla, el correo ya salio, asi que solo se avisa.
        std::string warning;
        const std::string sent = folderForRole(accountId, FolderRole::Sent);
        if (account.protocol == Protocol::Pop3) { // sin IMAP no hay APPEND: la copia queda en la carpeta local
            m_db.insertLocalMessage(account.id, sent.empty() ? kPopSent : sent, raw, FlagSeen, int64_t(std::time(nullptr)));
        } else if (!sent.empty() && !serverKeepsSentCopy(account)) { // Gmail ya la guardo al recibirla por SMTP
            std::string appendError;
            const bool ok = withSession(accountId, appendError, [&](ImapClient& client, const Account&, std::string& err) {
                return client.append(sent, raw, FlagSeen, err);
            });
            if (!ok)
                warning = tr("The message was sent, but it could not be saved to Sent: %1", {appendError});
        }
        finish(done, true, warning);
    });
}

void MailService::saveAttachment(int64_t messageId, int index, const std::string& path, Done done)
{
    enqueue([this, messageId, index, path, done = std::move(done)] {
        MessageRow row;
        if (!m_db.message(messageId, row)) {
            finish(done, false, tr("The message no longer exists"));
            return;
        }
        std::string error;
        auto writeAttachment = [&](const std::string& raw, std::string& err) {
            const ParsedMessage parsed = parseMessage(raw);
            if (index < 0 || size_t(index) >= parsed.attachments.size()) {
                err = tr("Attachment not found");
                return false;
            }
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << parsed.attachments[size_t(index)].data;
            if (!out) {
                err = tr("Could not write %1", {path});
                return false;
            }
            return true;
        };
        if (isPop(row.account)) {
            std::string raw;
            const bool ok = m_db.rawMessage(messageId, raw) && writeAttachment(raw, error);
            finish(done, ok, ok ? std::string() : (error.empty() ? tr("The message is not stored locally") : error));
            return;
        }
        const bool ok = withSession(row.account, error, [&](ImapClient& client, const Account&, std::string& err) {
            SelectInfo info;
            std::string raw;
            if (!selectFolder(client, row.folder, info, err) || !client.fetchRaw(row.uid, raw, err))
                return false;
            const ParsedMessage parsed = parseMessage(raw);
            if (index < 0 || size_t(index) >= parsed.attachments.size()) {
                err = tr("Attachment not found");
                return false;
            }
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << parsed.attachments[size_t(index)].data;
            if (!out) {
                err = tr("Could not write %1", {path});
                return false;
            }
            return true;
        });
        finish(done, ok, error);
    });
}

void MailService::testConnection(Account account, std::string password, Done done)
{
    enqueue([this, account = std::move(account), password = std::move(password), done = std::move(done)] {
        std::string error;
        if (account.protocol == Protocol::Pop3) {
            Pop3Client pop;
            if (!pop.connect(pop3Options(account), error)
                || !pop.login(account.username.empty() ? account.email : account.username, password, error)) {
                finish(done, false, "POP3: " + error);
                return;
            }
            std::string ignored;
            pop.quit(ignored);
            if (!smtpCheck(smtpOptions(account, password), error)) {
                finish(done, false, "SMTP: " + error);
                return;
            }
            finish(done, true, {});
            return;
        }
        ImapClient client;
        if (!client.connect(imapOptions(account), error)) {
            finish(done, false, "IMAP: " + error);
            return;
        }
        if (!client.login(account.username.empty() ? account.email : account.username, password, error)) {
            finish(done, false, "IMAP: " + error);
            return;
        }
        client.logout();
        if (!smtpCheck(smtpOptions(account, password), error)) {
            finish(done, false, "SMTP: " + error);
            return;
        }
        finish(done, true, {});
    });
}

} // namespace mailcore
