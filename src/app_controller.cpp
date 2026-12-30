#include "app_controller.h"

#include "tr.h"

#include <cctype>
#include <chrono>
#include <cstdint>
#include <utility>
#include <algorithm>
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

std::string folderDisplayName(const FolderRow& f)
{
    switch (f.role) {
    case FolderRole::Inbox: return tr("Inbox");
    case FolderRole::Sent: return tr("Sent");
    case FolderRole::Drafts: return tr("Drafts");
    case FolderRole::Trash: return tr("Trash");
    case FolderRole::Junk: return tr("Junk");
    case FolderRole::Archive: return tr("Archive");
    default: return f.name;
    }
}

const char* folderIconName(const FolderRow& f)
{
    switch (f.role) {
    case FolderRole::Inbox: return "mail-inbox";
    case FolderRole::Sent: return "mail-send";
    case FolderRole::Drafts: return "mail-drafts";
    case FolderRole::Trash: return "mail-trash";
    case FolderRole::Junk: return "mail-junk";
    case FolderRole::Archive: return "mail-archive";
    default: return "mail-folder";
    }
}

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
        m_folder = pathForRole(m_accountId, FolderRole::Inbox);
        if (m_folder.empty())
            m_folder = "INBOX";
        m_view = MailboxView::AllInboxes; // como Mail de macOS: se abre en "All Inboxes"
        reload();
    }
    startTimer();
    return true;
}

void AppController::startTimer()
{
    m_timer = m_loop.startTimer(std::chrono::minutes(3), true, [this] {
        if (!m_accountStore->accounts().empty() && !isBusy())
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

// El mensaje elegido esta en una Papelera (en una vista entre cuentas cada mensaje puede estar en una distinta).
bool AppController::inTrash() const
{
    const std::optional<MessageRow> row = selected();
    if (!row)
        return false;
    const auto it = m_folderInfo.find(row->account + "\n" + row->folder);
    return it != m_folderInfo.end() && it->second.second == FolderRole::Trash;
}

std::string AppController::pathForRole(const std::string& account, FolderRole role) const
{
    for (const FolderRow& f : const_cast<Database&>(m_db).folders(account))
        if (f.role == role)
            return f.path;
    return {};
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
    // nombres y funciones de las carpetas, para las filas de la lista y la barra lateral
    m_folderInfo.clear();
    for (const Account& a : m_accountStore->accounts())
        for (const FolderRow& f : m_db.folders(a.id))
            m_folderInfo[a.id + "\n" + f.path] = {folderDisplayName(f), f.role};

    switch (m_view) {
    case MailboxView::AllInboxes: m_messages = m_db.messagesForRole(FolderRole::Inbox, m_search, 1000); break;
    case MailboxView::AllDrafts: m_messages = m_db.messagesForRole(FolderRole::Drafts, m_search, 1000); break;
    case MailboxView::AllSent: m_messages = m_db.messagesForRole(FolderRole::Sent, m_search, 1000); break;
    case MailboxView::Flagged: m_messages = m_db.flaggedMessages(m_search, 1000); break;
    case MailboxView::Folder:
        m_messages = m_accountId.empty() ? std::vector<MessageRow>{}
                                         : m_db.messages(m_accountId, m_folder, m_search, 1000);
        break;
    }
    // quita de la seleccion los mensajes que ya no estan en la lista
    m_selectedIds.erase(std::remove_if(m_selectedIds.begin(), m_selectedIds.end(),
                                       [this](int64_t id) {
                                           return std::none_of(m_messages.begin(), m_messages.end(),
                                                               [id](const MessageRow& m) { return m.id == id; });
                                       }),
                        m_selectedIds.end());
    if (m_selectedId && !isMessageSelected(m_selectedId))
        m_selectedId = m_selectedIds.empty() ? 0 : m_selectedIds.front();
    if (!m_anchorId || !isMessageSelected(m_anchorId))
        m_anchorId = m_selectedIds.empty() ? 0 : m_selectedIds.front();
    // -------------------------
    if (onFoldersChanged)
        onFoldersChanged();
    if (onMessagesChanged)
        onMessagesChanged();
    if (onSelectionChanged)
        onSelectionChanged();
}

void AppController::selectView(MailboxView view)
{
    if (view == MailboxView::Folder || view == m_view)
        return;
    m_view = view;
    m_selectedId = 0;
    m_selectedIds.clear();
    m_anchorId = 0;
    m_search.clear();
    reload();
    if (view == MailboxView::AllDrafts)
        syncRoleEverywhere(FolderRole::Drafts);
    else if (view == MailboxView::AllSent)
        syncRoleEverywhere(FolderRole::Sent);
}

void AppController::syncRoleEverywhere(FolderRole role)
{
    for (const Account& a : m_accountStore->accounts()) {
        const std::string path = pathForRole(a.id, role);
        if (path.empty())
            continue;
        const std::string account = a.id;
        m_service->syncFolder(account, path, tracked([this](bool ok, const std::string& message) {
            reload();
            report(ok, ok ? std::string() : message);
        }));
    }
}

void AppController::selectFolder(std::string account, std::string path)
{
    if (m_view == MailboxView::Folder && account == m_accountId && path == m_folder)
        return;
    m_view = MailboxView::Folder;
    m_accountId = account;
    m_folder = path;
    m_selectedId = 0;
    m_selectedIds.clear();
    m_anchorId = 0;
    m_search.clear();
    reload();
    m_service->syncFolder(account, path, tracked([this, account, path](bool ok, const std::string& message) {
        if (m_view == MailboxView::Folder && account == m_accountId && path == m_folder)
            reload();
        else
            reload(); // los contadores de la barra lateral cambian aunque ya se mire otra cosa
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
    for (const Account& a : m_accountStore->accounts())
        refreshAccount(a.id);
}

// Sincroniza la lista de carpetas de la cuenta, su bandeja de entrada (contadores de la barra lateral)
// y la carpeta que muestra la vista actual.
void AppController::refreshAccount(std::string account)
{
    m_service->syncFolders(account, tracked([this, account](bool ok, const std::string& message) {
        if (!ok) {
            report(false, message);
            return;
        }
        reload();
        std::vector<std::string> toSync;
        auto add = [&](const std::string& path) {
            if (!path.empty() && std::find(toSync.begin(), toSync.end(), path) == toSync.end())
                toSync.push_back(path);
        };
        add(pathForRole(account, FolderRole::Inbox));
        if (m_view == MailboxView::AllDrafts)
            add(pathForRole(account, FolderRole::Drafts));
        else if (m_view == MailboxView::AllSent)
            add(pathForRole(account, FolderRole::Sent));
        else if (m_view == MailboxView::Folder && m_accountId == account)
            add(m_folder);
        for (const std::string& path : toSync) {
            m_service->syncFolder(account, path, tracked([this](bool ok2, const std::string& msg2) {
                reload();
                report(ok2, msg2);
            }));
        }
    }));
}

bool AppController::isMessageSelected(int64_t id) const
{
    return std::find(m_selectedIds.begin(), m_selectedIds.end(), id) != m_selectedIds.end();
}

void AppController::clearSelection()
{
    if (m_selectedIds.empty() && !m_selectedId)
        return;
    m_selectedIds.clear();
    m_anchorId = 0;
    m_selectedId = 0;
    if (onSelectionChanged)
        onSelectionChanged();
}

std::vector<MessageRow> AppController::selectedMessages() const
{
    std::vector<MessageRow> out;
    Database& db = const_cast<Database&>(m_db);
    for (const int64_t id : m_selectedIds) {
        MessageRow row;
        if (db.message(id, row))
            out.push_back(std::move(row));
    }
    if (out.empty()) {
        if (const std::optional<MessageRow> one = selected())
            out.push_back(*one);
    }
    return out;
}

void AppController::selectMessage(int64_t id, bool toggle, bool extend)
{
    // Shift: rango
    if (extend && m_anchorId) {
        size_t from = (size_t)-1, to = (size_t)-1;
        for (size_t i = 0; i < m_messages.size(); ++i) {
            if (m_messages[i].id == m_anchorId) from = i;
            if (m_messages[i].id == id) to = i;
        }
        if (from != (size_t)-1 && to != (size_t)-1) {
            if (from > to) std::swap(from, to);
            m_selectedIds.clear();
            for (size_t i = from; i <= to; ++i)
                m_selectedIds.push_back(m_messages[i].id);
            m_anchorId = id;
            if (onSelectionChanged)
                onSelectionChanged();
            return;
        }
    }

    // Ctrl: anade/quita
    if (toggle) {
        const auto it = std::find(m_selectedIds.begin(), m_selectedIds.end(), id);
        if (it == m_selectedIds.end())
            m_selectedIds.push_back(id);
        else
            m_selectedIds.erase(it);
        m_anchorId = id;
        if (m_selectedIds.size() == 1)
            m_selectedId = m_selectedIds.front();
        else if (!isMessageSelected(m_selectedId))
            m_selectedId = 0;
        if (onSelectionChanged)
            onSelectionChanged();
        return;
    }

    // Clic simple: selecciona solo ese
    m_selectedIds.assign(1, id);
    m_anchorId = id;
    m_selectedId = id;
    if (onSelectionChanged)
        onSelectionChanged();
}

void AppController::openMessage(int64_t id)
{
    m_selectedId = id;
    if (m_selectedIds.size() != 1 || m_selectedIds.front() != id) {
        m_selectedIds.assign(1, id);
        m_anchorId = id;
    }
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
    const std::vector<MessageRow> rows = selectedMessages();
    if (rows.empty())
        return;
    bool anyUnread = false;
    for (const MessageRow& row : rows)
        anyUnread = anyUnread || row.unread();
    const bool seen = anyUnread;
    auto remaining = std::make_shared<int>(int(rows.size()));
    for (const MessageRow& row : rows) {
        m_service->setFlag(row.id, FlagSeen, seen,
                           tracked([this, remaining](bool ok, const std::string& message) {
                               if (!ok) report(false, message);
                               if (--*remaining == 0) reload();
                           }));
    }
}

void AppController::toggleFlagged()
{
    const std::vector<MessageRow> rows = selectedMessages();
    if (rows.empty())
        return;
    bool anyUnflagged = false;
    for (const MessageRow& row : rows)
        anyUnflagged = anyUnflagged || !row.flagged();
    const bool flagged = anyUnflagged;
    auto remaining = std::make_shared<int>(int(rows.size()));
    for (const MessageRow& row : rows) {
        m_service->setFlag(row.id, FlagFlagged, flagged,
                           tracked([this, remaining](bool ok, const std::string& message) {
                               if (!ok) report(false, message);
                               if (--*remaining == 0) reload();
                           }));
    }
}

void AppController::deleteSelected()
{
    const std::vector<MessageRow> rows = selectedMessages();
    if (rows.empty())
        return;
    m_selectedIds.clear();
    m_anchorId = 0;
    m_selectedId = 0;
    if (onSelectionChanged)
        onSelectionChanged();
    auto remaining = std::make_shared<int>(int(rows.size()));
    for (const MessageRow& row : rows) {
        m_service->deleteMessage(row.id, tracked([this, remaining](bool ok, const std::string& message) {
            if (!ok) report(false, message);
            if (--*remaining == 0) reload();
        }));
    }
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
        m_view = MailboxView::AllInboxes;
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
        m_selectedIds.clear();
        m_anchorId = 0;
        m_view = MailboxView::AllInboxes;
    }
    reload();
    if (onAccountsChanged)
        onAccountsChanged();
    if (!m_accountStore->accounts().empty())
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


// ----------------------------------------------------------------------------------------------
// Presentacion: barra lateral y encabezado de la lista
// ----------------------------------------------------------------------------------------------

std::vector<SidebarEntry> AppController::sidebarEntries() const
{
    std::vector<SidebarEntry> out;
    Database& db = const_cast<Database&>(m_db);
    auto header = [&](std::string title) {
        SidebarEntry e;
        e.kind = SidebarEntry::Kind::Header;
        e.title = std::move(title);
        out.push_back(std::move(e));
    };
    auto item = [&](std::string title, const char* icon, int badge, MailboxView view, std::string account = {},
                    std::string folder = {}) {
        SidebarEntry e;
        e.title = std::move(title);
        e.icon = icon;
        e.badge = badge;
        e.view = view;
        e.account = std::move(account);
        e.folder = std::move(folder);
        e.selected = view == MailboxView::Folder
                         ? (m_view == MailboxView::Folder && e.account == m_accountId && e.folder == m_folder)
                         : m_view == view;
        out.push_back(std::move(e));
    };

    const std::vector<Account> accounts = m_accountStore->accounts();
    if (accounts.empty())
        return out;

    header(tr("Favorites"));
    item(tr("All Inboxes"), "mail-inbox", db.unreadCountForRole(FolderRole::Inbox), MailboxView::AllInboxes);
    item(tr("Flagged"), "mail-flag", 0, MailboxView::Flagged);
    item(tr("All Drafts"), "mail-drafts", 0, MailboxView::AllDrafts);
    item(tr("All Sent"), "mail-send", 0, MailboxView::AllSent);

    for (const Account& a : accounts) {
        header(a.email);
        for (const FolderRow& f : db.folders(a.id))
            if (f.selectable)
                item(folderDisplayName(f), folderIconName(f), f.unread, MailboxView::Folder, a.id, f.path);
    }
    return out;
}

std::string AppController::accountLabel(const std::string& accountId) const
{
    const auto a = m_accountStore->find(accountId);
    return a ? a->email : std::string();
}

std::string AppController::folderLabel(const MessageRow& m) const
{
    const auto it = m_folderInfo.find(m.account + "\n" + m.folder);
    return it == m_folderInfo.end() ? m.folder : it->second.first;
}

bool AppController::showsRecipients() const
{
    if (m_view == MailboxView::AllDrafts || m_view == MailboxView::AllSent)
        return true;
    if (m_view != MailboxView::Folder)
        return false;
    const auto it = m_folderInfo.find(m_accountId + "\n" + m_folder);
    return it != m_folderInfo.end()
           && (it->second.second == FolderRole::Sent || it->second.second == FolderRole::Drafts);
}

std::string AppController::selectionTitle() const
{
    switch (m_view) {
    case MailboxView::AllInboxes: return tr("All Inboxes");
    case MailboxView::Flagged: return tr("Flagged");
    case MailboxView::AllDrafts: return tr("All Drafts");
    case MailboxView::AllSent: return tr("All Sent");
    case MailboxView::Folder: {
        const auto it = m_folderInfo.find(m_accountId + "\n" + m_folder);
        return it == m_folderInfo.end() ? m_folder : it->second.first;
    }
    }
    return {};
}

std::string AppController::selectionSubtitle() const
{
    if (m_selectedIds.size() > 1)
        return tr("%1 selected", {std::to_string(m_selectedIds.size())});
    int unread = 0;
    for (const MessageRow& m : m_messages)
        unread += m.unread() ? 1 : 0;
    std::string counts;
    if (m_messages.empty())
        counts = tr("No messages");
    else if (m_messages.size() == 1)
        counts = tr("%1 message, %2 unread", {std::to_string(m_messages.size()), std::to_string(unread)});
    else
        counts = tr("%1 messages, %2 unread", {std::to_string(m_messages.size()), std::to_string(unread)});
    if (m_view == MailboxView::Folder && m_accountStore->accounts().size() > 1)
        return accountLabel(m_accountId) + " \u2013 " + counts;
    return counts;
}

} // namespace mail
