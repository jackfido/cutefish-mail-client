// Cache local en SQLite: carpetas, cabeceras, cuerpos y estado de lectura.
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "imap.h"
#include "mime.h"

struct sqlite3;

namespace mailcore {

struct FolderRow
{
    std::string account;
    std::string path;
    std::string name; // ultimo componente, para mostrar
    FolderRole role = FolderRole::None;
    uint32_t uidValidity = 0;
    int unread = 0;
    int total = 0;
    bool selectable = true;
};

struct MessageRow
{
    int64_t id = 0;
    std::string account, folder;
    uint32_t uid = 0;
    std::string fromName, fromEmail;
    std::string toList, ccList; // "Nombre <correo>, ..."
    std::string subject;
    std::string preview; // primeras palabras del cuerpo
    int64_t date = 0;
    std::string messageId, inReplyTo, references;
    int flags = 0;
    uint32_t size = 0;
    bool bodyFetched = false;
    bool hasAttachments = false;
    bool unread() const { return !(flags & FlagSeen); }
    bool flagged() const { return flags & FlagFlagged; }
};

struct AttachmentInfo
{
    int index = 0;
    std::string filename, contentType;
    size_t size = 0;
};

struct StoredBody
{
    std::string text, html;
    std::vector<AttachmentInfo> attachments;
};

class Database
{
public:
    Database() = default;
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // path vacio => ~/.local/share/cutefish/mail/mail.db ; ":memory:" para pruebas
    bool open(const std::string& path, std::string& error);

    void replaceFolders(const std::string& account, const std::vector<ImapFolder>& folders);
    std::vector<FolderRow> folders(const std::string& account);
    uint32_t uidValidity(const std::string& account, const std::string& folder);
    void setUidValidity(const std::string& account, const std::string& folder, uint32_t value);
    void clearFolder(const std::string& account, const std::string& folder);

    void upsertMessage(const std::string& account, const std::string& folder, const ImapHeaderInfo& header);
    std::map<uint32_t, int> uidFlags(const std::string& account, const std::string& folder);
    void setFlagsByUid(const std::string& account, const std::string& folder, uint32_t uid, int flags);
    void removeByUid(const std::string& account, const std::string& folder, uint32_t uid);
    std::vector<uint32_t> messagesWithoutHeaders(const std::string& account, const std::string& folder,
                                                 int limit = 200);
    bool repairHeadersFromMessage(const std::string& account, const std::string& folder, uint32_t uid,
                                  const std::string& raw);
    uint32_t maxUid(const std::string& account, const std::string& folder);

    std::vector<MessageRow> messages(const std::string& account, const std::string& folder,
                                     const std::string& search, int limit);
    // Vistas entre cuentas: "All Inboxes", "All Drafts", "All Sent" y "Flagged".
    std::vector<MessageRow> messagesForRole(FolderRole role, const std::string& search, int limit);
    std::vector<MessageRow> flaggedMessages(const std::string& search, int limit);
    int unreadCountForRole(FolderRole role);
    bool message(int64_t id, MessageRow& out);
    void setFlags(int64_t id, int flags);
    void removeMessage(int64_t id);

    void storeBody(int64_t id, const ParsedMessage& parsed);
    bool body(int64_t id, StoredBody& out);

    // --- cuentas POP3 / carpetas locales -------------------------------------------------
    // Guarda un mensaje completo (con su original) en una carpeta local. Devuelve su id.
    int64_t insertLocalMessage(const std::string& account, const std::string& folder, const std::string& raw,
                               int flags, int64_t fallbackDate);
    bool rawMessage(int64_t id, std::string& raw);
    void moveToFolder(int64_t id, const std::string& folder);
    std::set<std::string> popSeen(const std::string& account);   // UIDLs ya descargados alguna vez
    void markPopSeen(const std::string& account, const std::string& uidl);

    void removeAccount(const std::string& account);

private:
    sqlite3* m_db = nullptr;
    std::mutex m_mutex;
};

std::string defaultDatabasePath();

} // namespace mailcore
