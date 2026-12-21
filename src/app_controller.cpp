#include "app_controller.h"

#include "tr.h"

#include <cctype>
#include <chrono>
#include <cstdint>
#include <utility>
#include <ctime>

namespace mail {

using namespace mailcore;

namespace {

std::string lowerCopy(std::string s)
{
    for (char& c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string joinAddresses(const std::vector<Address>& list)
{
    std::string out;
    for (const Address& a : list)
        out += (out.empty() ? "" : ", ") + a.formatted();
    return out;
}

bool startsWithNoCase(const std::string& text, const std::string& prefix)
{
    return lowerCopy(text.substr(0, prefix.size())) == prefix;
}

std::string quoted(const std::string& text)
{
    std::string out = "> ";
    for (const char c : text) {
        if (c == '\r')
            continue;
        out += c;
        if (c == '\n')
            out += "> ";
    }
    return out;
}

// Sin el cuerpo guardado se responde igual, solo sin cita.
std::string bodyText(Database& db, int64_t id)
{
    StoredBody body;
    return db.body(id, body) ? body.text : std::string();
}

} // namespace

std::string formatDate(int64_t epoch, bool full)
{
    if (epoch <= 0)
        return {};
    const std::time_t t = std::time_t(epoch);
    std::tm tm{};
    localtime_r(&t, &tm);
    const std::time_t now = std::time(nullptr);
    std::tm today{};
    localtime_r(&now, &today);

    // Orden de fecha segun el idioma: dia/mes en espanol, anio-mes-dia en ingles.
    const bool es = ::mailcore::i18n::language() == ::mailcore::Language::Spanish;
    char buffer[64] = "";
    if (full)
        std::strftime(buffer, sizeof(buffer), es ? "%d/%m/%Y %H:%M" : "%Y-%m-%d %H:%M", &tm);
    else if (tm.tm_year == today.tm_year && tm.tm_yday == today.tm_yday)
        std::strftime(buffer, sizeof(buffer), "%H:%M", &tm);
    else if (tm.tm_year == today.tm_year)
        std::strftime(buffer, sizeof(buffer), es ? "%d/%m" : "%m-%d", &tm);
    else
        std::strftime(buffer, sizeof(buffer), es ? "%d/%m/%y" : "%y-%m-%d", &tm);
    return buffer;
}

AppController::AppController(base::EventLoop& loop)
    : m_loop(loop)
{
}

AppController::~AppController()
{
    if (m_timer >= 0)
        m_loop.stopTimer(m_timer);
    m_service.reset(); // detiene el hilo antes de destruir lo demas
}

bool AppController::init(std::string& error)
{
    if (!m_db.open({}, error))
        return false;
    m_accountStore = std::make_unique<AccountStore>();
    if (!m_accountStore->load(error))
        return false;
    m_secrets = std::make_unique<FallbackSecretStore>(createKeyringSecretStore(), createFileSecretStore());

    const base::LoopHandle handle = m_loop.handle();
    m_service = std::make_unique<MailService>(
        m_db, *m_accountStore, *m_secrets,
        [handle](std::function<void()> task) { handle.post(std::move(task)); });

    const std::vector<Account> all = m_accountStore->accounts();
    if (!all.empty()) {
        m_accountId = all.front().id;
        const std::vector<FolderRow> rows = m_db.folders(m_accountId);
        for (const FolderRow& f : rows)
            if (f.role == FolderRole::Inbox)
                m_folder = f.path;
        if (m_folder.empty())
            m_folder = "INBOX";
        reload();
    }
    startTimer();
    return true;
}

void AppController::startTimer()
{
    m_timer = m_loop.startTimer(std::chrono::minutes(3), true, [this] {
        if (!m_accountId.empty() && !isBusy())
            refresh();
    });
}

std::vector<FolderRow> AppController::folders() const
{
    return m_accountId.empty() ? std::vector<FolderRow>{} : const_cast<Database&>(m_db).folders(m_accountId);
}

std::optional<MessageRow> AppController::selected() const
{
    MessageRow row;
    if (m_selectedId && const_cast<Database&>(m_db).message(m_selectedId, row))
        return row;
    return std::nullopt;
}

bool AppController::selectedBody(StoredBody& body) const
{
    return m_selectedId && const_cast<Database&>(m_db).body(m_selectedId, body);
}

bool AppController::inTrash() const
{
    for (const FolderRow& f : folders())
        if (f.path == m_folder)
            return f.role == FolderRole::Trash;
    return false;
}

void AppController::begin()
{
    if (m_pending++ == 0 && onBusyChanged)
        onBusyChanged(true);
}

void AppController::end()
{
    if (--m_pending == 0 && onBusyChanged)
        onBusyChanged(false);
}

void AppController::report(bool ok, const std::string& message)
{
    if (onStatus && (!ok || !message.empty()))
        onStatus(message, !ok);
}

MailService::Done AppController::tracked(MailService::Done after)
{
    begin();
    return [this, after = std::move(after)](bool ok, const std::string& message) {
        end();
        if (after)
            after(ok, message);
    };
}

void AppController::reload()
{
    m_messages = m_accountId.empty() ? std::vector<MessageRow>{}
                                     : m_db.messages(m_accountId, m_folder, m_search, 1000);
    if (m_selectedId) {
        bool present = false;
        for (const MessageRow& m : m_messages)
            present = present || m.id == m_selectedId;
        if (!present)
            m_selectedId = 0;
    }
    if (onFoldersChanged)
        onFoldersChanged();
    if (onMessagesChanged)
        onMessagesChanged();
    if (onSelectionChanged)
        onSelectionChanged();
}

void AppController::selectAccount(std::string id)
{
    if (id == m_accountId || !m_accountStore->find(id))
        return;
    m_accountId = id;
    m_folder = "INBOX";
    for (const FolderRow& f : m_db.folders(id))
        if (f.role == FolderRole::Inbox)
            m_folder = f.path;
    m_selectedId = 0;
    m_search.clear();
    reload();
    refresh();
}

void AppController::selectFolder(std::string path)
{
    if (path == m_folder)
        return;
    m_folder = path;
    m_selectedId = 0;
    m_search.clear();
    reload();
    const std::string account = m_accountId;
    m_service->syncFolder(account, path, tracked([this, account, path](bool ok, const std::string& message) {
        if (account == m_accountId && path == m_folder)
            reload();
        report(ok, message);
    }));
}

void AppController::setSearch(std::string text)
{
    m_search = std::move(text);
    reload();
}

void AppController::refresh()
{
    if (m_accountId.empty())
        return;
    const std::string account = m_accountId;
    m_service->syncFolders(account, tracked([this, account](bool ok, const std::string& message) {
        if (!ok) {
            report(false, message);
            return;
        }
        if (account != m_accountId)
            return;
        if (m_folder.empty() || m_folder == "INBOX")
            for (const FolderRow& f : m_db.folders(account))
                if (f.role == FolderRole::Inbox)
                    m_folder = f.path;
        reload();
        const std::string folder = m_folder;
        m_service->syncFolder(account, folder, tracked([this, account, folder](bool ok2, const std::string& msg2) {
            if (account == m_accountId && folder == m_folder)
                reload();
            report(ok2, msg2);
        }));
    }));
}

void AppController::openMessage(int64_t id)
{
    m_selectedId = id;
    if (onSelectionChanged)
        onSelectionChanged();
    const std::optional<MessageRow> row = selected();
    if (!row)
        return;

    auto markRead = [this, id] {
        const std::optional<MessageRow> now = selected();
        if (!now || now->id != id || !now->unread())
            return;
        m_service->setFlag(id, FlagSeen, true, tracked([this](bool ok, const std::string& message) {
            if (ok)
                reload();
            else
                report(false, message);
        }));
    };

    if (row->bodyFetched) {
        markRead();
        return;
    }
    m_service->fetchBody(id, tracked([this, id, markRead](bool ok, const std::string& message) {
        if (m_selectedId == id && onSelectionChanged)
            onSelectionChanged();
        if (ok)
            markRead();
        else
            report(false, message);
    }));
}

void AppController::closeMessage()
{
    m_selectedId = 0;
    if (onSelectionChanged)
        onSelectionChanged();
}

void AppController::toggleRead()
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return;
    m_service->setFlag(row->id, FlagSeen, row->unread(), tracked([this](bool ok, const std::string& message) {
        if (ok)
            reload();
        else
            report(false, message);
    }));
}

void AppController::toggleFlagged()
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return;
    m_service->setFlag(row->id, FlagFlagged, !row->flagged(), tracked([this](bool ok, const std::string& message) {
        if (ok)
            reload();
        else
            report(false, message);
    }));
}

void AppController::deleteSelected()
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return;
    m_selectedId = 0;
    if (onSelectionChanged)
        onSelectionChanged();
    m_service->deleteMessage(row->id, tracked([this](bool ok, const std::string& message) {
        reload();
        report(ok, ok ? std::string() : message);
    }));
}

void AppController::saveAttachment(int index, std::string path)
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return;
    m_service->saveAttachment(row->id, index, path, tracked([this, path](bool ok, const std::string& message) {
        report(ok, ok ? tr("Attachment saved to %1", {path}) : message);
    }));
}

ComposeDraft AppController::newDraft() const
{
    ComposeDraft draft;
    draft.accountId = m_accountId;
    if (const auto a = m_accountStore->find(m_accountId); a && !a->signature.empty())
        draft.body = "\n\n-- \n" + a->signature;
    return draft;
}

std::optional<ComposeDraft> AppController::replyDraft(bool replyAll) const
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return std::nullopt;
    ComposeDraft draft = newDraft();
    draft.accountId = row->account;

    const std::string self = lowerCopy(m_accountStore->find(row->account) ? m_accountStore->find(row->account)->email : "");
    const std::string fromText = row->fromName.empty() ? row->fromEmail : row->fromName + " <" + row->fromEmail + ">";
    draft.to = fromText;
    if (replyAll) {
        std::string others;
        for (const std::string* list : {&row->toList, &row->ccList}) {
            for (const Address& a : parseAddressList(*list)) {
                if (lowerCopy(a.email) == self || lowerCopy(a.email) == lowerCopy(row->fromEmail))
                    continue;
                others += (others.empty() ? "" : ", ") + a.formatted();
            }
        }
        draft.cc = others;
    }
    draft.subject = startsWithNoCase(row->subject, "re:") ? row->subject : "Re: " + row->subject;
    draft.inReplyTo = row->messageId;
    draft.references = row->references.empty() ? row->messageId : row->references + " " + row->messageId;

    const std::string text = bodyText(const_cast<Database&>(m_db), row->id);
    const std::string who = row->fromName.empty() ? row->fromEmail : row->fromName;
    std::string signature;
    if (const auto a = m_accountStore->find(row->account); a && !a->signature.empty())
        signature = "\n-- \n" + a->signature + "\n";
    draft.body = "\n\n" + tr("On %1, %2 wrote:", {formatDate(row->date, true), who}) + "\n" + quoted(text) + "\n" + signature;
    return draft;
}

std::optional<ComposeDraft> AppController::forwardDraft() const
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return std::nullopt;
    ComposeDraft draft = newDraft();
    draft.accountId = row->account;
    draft.subject = startsWithNoCase(row->subject, "fwd:") || startsWithNoCase(row->subject, "rv:")
                        ? row->subject
                        : "Fwd: " + row->subject;
    const std::string text = bodyText(const_cast<Database&>(m_db), row->id);
    const std::string sender = row->fromName.empty() ? row->fromEmail : row->fromName + " <" + row->fromEmail + ">";
    draft.body = "\n\n" + tr("---------- Forwarded message ----------") + "\n" + tr("From: %1", {sender}) + "\n"
                 + tr("Date: %1", {formatDate(row->date, true)}) + "\n" + tr("Subject: %1", {row->subject}) + "\n"
                 + tr("To: %1", {row->toList}) + "\n\n" + text;
    return draft;
}

std::string AppController::addAccount(Account account, const std::string& password, bool allowFileSecret,
                                      std::string& error)
{
    const std::string id = m_accountStore->add(std::move(account));
    if (!m_secrets->storeWithConsent(id, password, allowFileSecret, error)) {
        m_accountStore->remove(id);
        return {};
    }
    if (!m_accountStore->save(error)) {
        m_secrets->remove(id);
        m_accountStore->remove(id);
        return {};
    }
    if (m_accountId.empty()) {
        m_accountId = id;
        m_folder = "INBOX";
    }
    if (onAccountsChanged)
        onAccountsChanged();
    refresh();
    return id;
}

bool AppController::updateAccount(const Account& account, const std::string& password, bool allowFileSecret,
                                  std::string& error)
{
    if (!m_accountStore->update(account)) {
        error = tr("The account no longer exists");
        return false;
    }
    if (!password.empty() && !m_secrets->storeWithConsent(account.id, password, allowFileSecret, error))
        return false;
    if (!m_accountStore->save(error))
        return false;
    m_service->forgetAccount(account.id); // reconectar con la nueva configuración
    if (onAccountsChanged)
        onAccountsChanged();
    return true;
}

bool AppController::removeAccount(const std::string& id, std::string& error)
{
    m_service->forgetAccount(id);
    m_secrets->remove(id);
    m_accountStore->remove(id);
    m_db.removeAccount(id);
    if (!m_accountStore->save(error))
        return false;
    if (m_accountId == id) {
        const std::vector<Account> rest = m_accountStore->accounts();
        m_accountId = rest.empty() ? std::string() : rest.front().id;
        m_folder = "INBOX";
        m_selectedId = 0;
    }
    reload();
    if (onAccountsChanged)
        onAccountsChanged();
    if (!m_accountId.empty())
        refresh();
    return true;
}

void AppController::testAccount(const Account& account, const std::string& password, MailService::Done done)
{
    m_service->testConnection(account, password, std::move(done));
}

void AppController::send(const std::string& accountId, OutgoingMessage message, MailService::Done done)
{
    m_service->send(accountId, std::move(message),
                    tracked([this, done = std::move(done)](bool ok, const std::string& text) {
                        if (ok)
                            reload(); // aparece en Enviados (cuentas POP3: copia local)
                        if (done)
                            done(ok, text);
                    }));
}

} // namespace mail
