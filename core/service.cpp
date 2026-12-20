#include "service.h"

#include <fstream>

namespace mailcore {

namespace {

bool connectionLost(const std::string& error)
{
    return error.find("Se perdio la conexion") != std::string::npos
           || error.find("No se pudo enviar") != std::string::npos;
}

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
        error = "No hay contrasena guardada para " + account.email;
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
        error = "La cuenta ya no existe";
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
    return true;
}

void MailService::syncFolder(const std::string& accountId, const std::string& folder, Done done)
{
    enqueue([this, accountId, folder, done = std::move(done)] {
        std::string error;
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
            finish(done, false, "El mensaje ya no existe");
            return;
        }
        std::string error;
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
            finish(done, false, "El mensaje ya no existe");
            return;
        }
        std::string error;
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
            finish(done, false, "El mensaje ya no existe");
            return;
        }
        const std::string trash = folderForRole(row.account, FolderRole::Trash);
        std::string error;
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
            finish(done, false, "La cuenta ya no existe");
            return;
        }
        const Account account = *found;
        const std::optional<std::string> password = m_secrets.lookup(account.id);
        if (!password) {
            finish(done, false, "No hay contrasena guardada para " + account.email);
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
        if (!sent.empty()) {
            std::string appendError;
            const bool ok = withSession(accountId, appendError, [&](ImapClient& client, const Account&, std::string& err) {
                return client.append(sent, raw, FlagSeen, err);
            });
            if (!ok)
                warning = "El mensaje se envio, pero no se pudo guardar en Enviados: " + appendError;
        }
        finish(done, true, warning);
    });
}

void MailService::saveAttachment(int64_t messageId, int index, const std::string& path, Done done)
{
    enqueue([this, messageId, index, path, done = std::move(done)] {
        MessageRow row;
        if (!m_db.message(messageId, row)) {
            finish(done, false, "El mensaje ya no existe");
            return;
        }
        std::string error;
        const bool ok = withSession(row.account, error, [&](ImapClient& client, const Account&, std::string& err) {
            SelectInfo info;
            std::string raw;
            if (!selectFolder(client, row.folder, info, err) || !client.fetchRaw(row.uid, raw, err))
                return false;
            const ParsedMessage parsed = parseMessage(raw);
            if (index < 0 || size_t(index) >= parsed.attachments.size()) {
                err = "Adjunto no encontrado";
                return false;
            }
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << parsed.attachments[size_t(index)].data;
            if (!out) {
                err = "No se pudo escribir " + path;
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
