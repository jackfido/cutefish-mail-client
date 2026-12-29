#include "database.h"

#include "i18n.h"

#include <string_view>
#include <utility>
#include <sqlite3.h>
#include <sys/stat.h>

#include <cstdlib>

namespace mailcore {

namespace {

class Stmt
{
public:
    Stmt(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &m_stmt, nullptr); }
    ~Stmt() { sqlite3_finalize(m_stmt); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;

    Stmt& text(int i, const std::string& v) { sqlite3_bind_text(m_stmt, i, v.c_str(), int(v.size()), SQLITE_TRANSIENT); return *this; }
    Stmt& blob(int i, const std::string& v) { sqlite3_bind_blob(m_stmt, i, v.data(), int(v.size()), SQLITE_TRANSIENT); return *this; }
    std::string blobAt(int col) const
    {
        const void* data = sqlite3_column_blob(m_stmt, col);
        return data ? std::string(static_cast<const char*>(data), size_t(sqlite3_column_bytes(m_stmt, col))) : std::string();
    }
    Stmt& integer(int i, int64_t v) { sqlite3_bind_int64(m_stmt, i, v); return *this; }
    bool step() { return sqlite3_step(m_stmt) == SQLITE_ROW; }
    void run() { sqlite3_step(m_stmt); }
    int64_t i(int col) const { return sqlite3_column_int64(m_stmt, col); }
    // Todo texto leido de la cache pasa por el saneado: las bases creadas por versiones
    // anteriores pueden contener bytes invalidos que romperian los widgets de texto.
    std::string s(int col) const
    {
        const unsigned char* t = sqlite3_column_text(m_stmt, col);
        if (!t)
            return {};
        const std::string_view view(reinterpret_cast<const char*>(t), size_t(sqlite3_column_bytes(m_stmt, col)));
        return isValidUtf8(view) ? std::string(view) : sanitizeUtf8(view);
    }

private:
    sqlite3_stmt* m_stmt = nullptr;
};

std::string joinAddresses(const std::vector<Address>& list)
{
    std::string out;
    for (const Address& a : list)
        out += (out.empty() ? "" : ", ") + a.formatted();
    return out;
}

void readMessage(Stmt& s, MessageRow& m)
{
    m.id = s.i(0);
    m.account = s.s(1);
    m.folder = s.s(2);
    m.uid = uint32_t(s.i(3));
    m.fromName = clampUtf8(s.s(4), 200);
    m.fromEmail = clampUtf8(s.s(5), 320);
    m.toList = clampUtf8(s.s(6), 2000);
    m.ccList = clampUtf8(s.s(7), 2000);
    m.subject = clampUtf8(s.s(8), 500);
    m.date = s.i(9);
    if (m.date < 0 || m.date > 4102444800LL)
        m.date = 0;
    m.messageId = s.s(10);
    m.inReplyTo = s.s(11);
    m.references = s.s(12);
    m.flags = int(s.i(13));
    m.size = uint32_t(s.i(14));
    m.bodyFetched = s.i(15) != 0;
    m.hasAttachments = s.i(16) != 0;
    m.preview = clampUtf8(s.s(17), 400);
}

const char* kMessageColumns =
    "id, account, folder, uid, from_name, from_email, to_list, cc_list, subject, date, message_id, "
    "in_reply_to, refs, flags, size, body_fetched, has_attachments, preview";

} // namespace

std::string defaultDatabasePath()
{
    const char* xdg = std::getenv("XDG_DATA_HOME");
    std::string base;
    if (xdg && *xdg)
        base = xdg;
    else if (const char* home = std::getenv("HOME"))
        base = std::string(home) + "/.local/share";
    else
        base = ".";
    return base + "/cutefish/mail/mail.db";
}

Database::~Database()
{
    if (m_db)
        sqlite3_close(m_db);
}

bool Database::open(const std::string& pathIn, std::string& error)
{
    const std::string path = pathIn.empty() ? defaultDatabasePath() : pathIn;
    if (path != ":memory:") {
        for (size_t pos = path.find('/', 1); pos != std::string::npos; pos = path.find('/', pos + 1))
            mkdir(path.substr(0, pos).c_str(), 0700);
    }
    if (sqlite3_open_v2(path.c_str(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK) {
        error = tr("Could not open the database: %1", {sqlite3_errmsg(m_db)});
        return false;
    }
    const char* schema = R"sql(
        PRAGMA journal_mode=WAL;
        PRAGMA foreign_keys=ON;
        CREATE TABLE IF NOT EXISTS folders(
            account TEXT NOT NULL, path TEXT NOT NULL, role INTEGER NOT NULL DEFAULT 0,
            selectable INTEGER NOT NULL DEFAULT 1, uidvalidity INTEGER NOT NULL DEFAULT 0,
            PRIMARY KEY(account, path));
        CREATE TABLE IF NOT EXISTS messages(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            account TEXT NOT NULL, folder TEXT NOT NULL, uid INTEGER NOT NULL,
            from_name TEXT, from_email TEXT, to_list TEXT, cc_list TEXT, subject TEXT,
            date INTEGER, message_id TEXT, in_reply_to TEXT, refs TEXT,
            flags INTEGER NOT NULL DEFAULT 0, size INTEGER NOT NULL DEFAULT 0,
            body_text TEXT, body_html TEXT,
            body_fetched INTEGER NOT NULL DEFAULT 0, has_attachments INTEGER NOT NULL DEFAULT 0,
            UNIQUE(account, folder, uid));
        CREATE INDEX IF NOT EXISTS idx_messages_folder ON messages(account, folder, date DESC);
        CREATE TABLE IF NOT EXISTS attachments(
            message_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,
            idx INTEGER NOT NULL, filename TEXT, content_type TEXT, size INTEGER,
            PRIMARY KEY(message_id, idx));
    )sql";
    char* message = nullptr;
    if (sqlite3_exec(m_db, schema, nullptr, nullptr, &message) != SQLITE_OK) {
        error = message ? message : tr("Error creating the database schema");
        sqlite3_free(message);
        return false;
    }
    // Migraciones: bases creadas por versiones anteriores no tienen estas columnas.
    auto hasColumn = [&](const char* table, const char* column) {
        Stmt s(m_db, (std::string("PRAGMA table_info(") + table + ")").c_str());
        while (s.step())
            if (s.s(1) == column)
                return true;
        return false;
    };
    if (!hasColumn("messages", "server_id"))
        sqlite3_exec(m_db, "ALTER TABLE messages ADD COLUMN server_id TEXT", nullptr, nullptr, nullptr);
    if (!hasColumn("messages", "preview"))
        sqlite3_exec(m_db, "ALTER TABLE messages ADD COLUMN preview TEXT", nullptr, nullptr, nullptr);
    if (!hasColumn("messages", "raw"))
        sqlite3_exec(m_db, "ALTER TABLE messages ADD COLUMN raw BLOB", nullptr, nullptr, nullptr);
    sqlite3_exec(m_db,
                 "CREATE TABLE IF NOT EXISTS pop_seen(account TEXT NOT NULL, uidl TEXT NOT NULL, "
                 "PRIMARY KEY(account, uidl))",
                 nullptr, nullptr, nullptr);
    return true;
}

void Database::replaceFolders(const std::string& account, const std::vector<ImapFolder>& folders)
{
    std::lock_guard lock(m_mutex);
    sqlite3_exec(m_db, "BEGIN", nullptr, nullptr, nullptr);
    for (const ImapFolder& f : folders) {
        Stmt s(m_db, "INSERT INTO folders(account,path,role,selectable) VALUES(?,?,?,?) "
                     "ON CONFLICT(account,path) DO UPDATE SET role=excluded.role, selectable=excluded.selectable");
        s.text(1, account).text(2, f.path).integer(3, int(f.role)).integer(4, f.selectable ? 1 : 0).run();
    }
    // quitar carpetas que ya no existen en el servidor
    std::string keep;
    {
        Stmt all(m_db, "SELECT path FROM folders WHERE account=?");
        all.text(1, account);
        std::vector<std::string> stale;
        while (all.step()) {
            const std::string path = all.s(0);
            bool found = false;
            for (const ImapFolder& f : folders)
                if (f.path == path) { found = true; break; }
            if (!found)
                stale.push_back(path);
        }
        for (const std::string& path : stale) {
            Stmt d1(m_db, "DELETE FROM messages WHERE account=? AND folder=?");
            d1.text(1, account).text(2, path).run();
            Stmt d2(m_db, "DELETE FROM folders WHERE account=? AND path=?");
            d2.text(1, account).text(2, path).run();
        }
    }
    sqlite3_exec(m_db, "COMMIT", nullptr, nullptr, nullptr);
}

std::vector<FolderRow> Database::folders(const std::string& account)
{
    std::lock_guard lock(m_mutex);
    std::vector<FolderRow> out;
    Stmt s(m_db, "SELECT f.path, f.role, f.selectable, f.uidvalidity, "
                 "(SELECT COUNT(*) FROM messages m WHERE m.account=f.account AND m.folder=f.path AND (m.flags & 1)=0), "
                 "(SELECT COUNT(*) FROM messages m WHERE m.account=f.account AND m.folder=f.path) "
                 "FROM folders f WHERE f.account=? ORDER BY f.role=1 DESC, f.role=0, f.role, f.path");
    s.text(1, account);
    while (s.step()) {
        FolderRow row;
        row.account = account;
        row.path = s.s(0);
        row.role = FolderRole(s.i(1));
        row.selectable = s.i(2) != 0;
        row.uidValidity = uint32_t(s.i(3));
        row.unread = int(s.i(4));
        row.total = int(s.i(5));
        const size_t slash = row.path.find_last_of("/.");
        row.name = slash == std::string::npos || row.role == FolderRole::Inbox ? row.path : row.path.substr(slash + 1);
        out.push_back(std::move(row));
    }
    return out;
}

uint32_t Database::uidValidity(const std::string& account, const std::string& folder)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "SELECT uidvalidity FROM folders WHERE account=? AND path=?");
    s.text(1, account).text(2, folder);
    return s.step() ? uint32_t(s.i(0)) : 0;
}

void Database::setUidValidity(const std::string& account, const std::string& folder, uint32_t value)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "UPDATE folders SET uidvalidity=? WHERE account=? AND path=?");
    s.integer(1, value).text(2, account).text(3, folder).run();
}

void Database::clearFolder(const std::string& account, const std::string& folder)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "DELETE FROM messages WHERE account=? AND folder=?");
    s.text(1, account).text(2, folder).run();
}

/*
void Database::upsertMessage(const std::string& account, const std::string& folder, const ImapHeaderInfo& h)
{
    const ParsedMessage p = parseHeaders(h.rawHeaders);
    const Address from = p.from.empty() ? Address{} : p.from.front();
    std::string partial = h.rawHeaders;
    if (partial.size() < 4 || partial.compare(partial.size() - 4, 4, "\r\n\r\n") != 0)
        partial += partial.size() >= 2 && partial.compare(partial.size() - 2, 2, "\r\n") == 0 ? "\r\n" : "\r\n\r\n";
    const std::string preview = h.partialText.empty() ? std::string() : makePreview(partial + h.partialText);
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "INSERT INTO messages(account,folder,uid,from_name,from_email,to_list,cc_list,subject,date,"
                 "message_id,in_reply_to,refs,flags,size,preview) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
                 "ON CONFLICT(account,folder,uid) DO UPDATE SET flags=excluded.flags, "
                 "preview=CASE WHEN excluded.preview != '' THEN excluded.preview ELSE messages.preview END");
    s.text(1, account).text(2, folder).integer(3, h.uid).text(4, from.name).text(5, from.email)
        .text(6, joinAddresses(p.to)).text(7, joinAddresses(p.cc)).text(8, p.subject)
        .integer(9, p.date ? p.date : h.internalDate).text(10, p.messageId).text(11, p.inReplyTo)
        .text(12, p.references).integer(13, h.flags).integer(14, h.size).text(15, preview).run();
}
*/

void Database::upsertMessage(const std::string& account, const std::string& folder, const ImapHeaderInfo& h)
{
    const ParsedMessage p = parseHeaders(h.rawHeaders);
    const Address from = p.from.empty() ? Address{} : p.from.front();
    std::string partial = h.rawHeaders;
    if (partial.size() < 4 || partial.compare(partial.size() - 4, 4, "\r\n\r\n") != 0)
        partial += partial.size() >= 2 && partial.compare(partial.size() - 2, 2, "\r\n") == 0 ? "\r\n" : "\r\n\r\n";
    const std::string preview = h.partialText.empty() ? std::string() : makePreview(partial + h.partialText);
    std::lock_guard lock(m_mutex);
    // Una fila sin remitente ni asunto quedo rota (versiones anteriores guardaban las
    // cabeceras en el cuerpo): se reescribe entera con lo que llega ahora.
    bool broken = false;
    {
        Stmt q(m_db, "SELECT 1 FROM messages WHERE account=? AND folder=? AND uid=? "
                     "AND COALESCE(from_email,'')='' AND COALESCE(subject,'')='' LIMIT 1");
        q.text(1, account).text(2, folder).integer(3, h.uid);
        broken = q.step();
    }
    if (broken) {
        Stmt u(m_db, "UPDATE messages SET from_name=?, from_email=?, to_list=?, cc_list=?, subject=?, date=?, "
                     "message_id=?, in_reply_to=?, refs=?, flags=?, size=?, preview=? "
                     "WHERE account=? AND folder=? AND uid=?");
        u.text(1, from.name).text(2, from.email).text(3, joinAddresses(p.to)).text(4, joinAddresses(p.cc))
            .text(5, p.subject).integer(6, p.date ? p.date : h.internalDate).text(7, p.messageId)
            .text(8, p.inReplyTo).text(9, p.references).integer(10, h.flags).integer(11, h.size)
            .text(12, preview).text(13, account).text(14, folder).integer(15, h.uid).run();
        return;
    }
    Stmt s(m_db, "INSERT INTO messages(account,folder,uid,from_name,from_email,to_list,cc_list,subject,date,"
                 "message_id,in_reply_to,refs,flags,size,preview) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
                 "ON CONFLICT(account,folder,uid) DO UPDATE SET flags=excluded.flags, "
                 "preview=CASE WHEN excluded.preview != '' THEN excluded.preview ELSE messages.preview END");
    s.text(1, account).text(2, folder).integer(3, h.uid).text(4, from.name).text(5, from.email)
        .text(6, joinAddresses(p.to)).text(7, joinAddresses(p.cc)).text(8, p.subject)
        .integer(9, p.date ? p.date : h.internalDate).text(10, p.messageId).text(11, p.inReplyTo)
        .text(12, p.references).integer(13, h.flags).integer(14, h.size).text(15, preview).run();
}

std::map<uint32_t, int> Database::uidFlags(const std::string& account, const std::string& folder)
{
    std::lock_guard lock(m_mutex);
    std::map<uint32_t, int> out;
    Stmt s(m_db, "SELECT uid, flags FROM messages WHERE account=? AND folder=?");
    s.text(1, account).text(2, folder);
    while (s.step())
        out[uint32_t(s.i(0))] = int(s.i(1));
    return out;
}

void Database::setFlagsByUid(const std::string& account, const std::string& folder, uint32_t uid, int flags)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "UPDATE messages SET flags=? WHERE account=? AND folder=? AND uid=?");
    s.integer(1, flags).text(2, account).text(3, folder).integer(4, uid).run();
}

void Database::removeByUid(const std::string& account, const std::string& folder, uint32_t uid)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "DELETE FROM messages WHERE account=? AND folder=? AND uid=?");
    s.text(1, account).text(2, folder).integer(3, uid).run();
}

std::vector<uint32_t> Database::messagesWithoutHeaders(const std::string& account, const std::string& folder,
                                                       int limit)
{
    std::lock_guard lock(m_mutex);
    std::vector<uint32_t> out;
    Stmt s(m_db, ("SELECT uid FROM messages WHERE account=? AND folder=? "
                 "AND COALESCE(from_email,'')='' AND COALESCE(subject,'')='' "
                 "ORDER BY uid DESC LIMIT " + std::to_string(limit)).c_str());
    s.text(1, account).text(2, folder);
    while (s.step())
        out.push_back(uint32_t(s.i(0)));
    return out;
}

// Ultimo recurso de reparacion: sacar las cabeceras del mensaje completo.
bool Database::repairHeadersFromMessage(const std::string& account, const std::string& folder, uint32_t uid,
                                        const std::string& raw)
{
    const ParsedMessage p = parseMessage(raw);
    const Address from = p.from.empty() ? Address{} : p.from.front();
    if (p.subject.empty() && from.email.empty())
        return false;
    const std::string preview = previewFromText(p.text.empty() ? htmlToText(p.html) : p.text);
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "UPDATE messages SET from_name=?, from_email=?, to_list=?, cc_list=?, subject=?, date=?, "
                 "message_id=?, in_reply_to=?, refs=?, preview=? WHERE account=? AND folder=? AND uid=?");
    s.text(1, from.name).text(2, from.email).text(3, joinAddresses(p.to)).text(4, joinAddresses(p.cc))
        .text(5, p.subject).integer(6, p.date).text(7, p.messageId).text(8, p.inReplyTo)
        .text(9, p.references).text(10, preview).text(11, account).text(12, folder).integer(13, uid).run();
    return true;
}

uint32_t Database::maxUid(const std::string& account, const std::string& folder)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "SELECT COALESCE(MAX(uid),0) FROM messages WHERE account=? AND folder=?");
    s.text(1, account).text(2, folder);
    return s.step() ? uint32_t(s.i(0)) : 0;
}

std::vector<MessageRow> Database::messages(const std::string& account, const std::string& folder,
                                           const std::string& search, int limit)
{
    std::lock_guard lock(m_mutex);
    std::vector<MessageRow> out;
    std::string sql = std::string("SELECT ") + kMessageColumns + " FROM messages WHERE account=? AND folder=?";
    if (!search.empty())
        sql += " AND (subject LIKE ?3 ESCAPE '\\' OR from_name LIKE ?3 ESCAPE '\\' OR from_email LIKE ?3 ESCAPE '\\' "
               "OR body_text LIKE ?3 ESCAPE '\\')";
    sql += " ORDER BY date DESC, uid DESC LIMIT " + std::to_string(limit);
    Stmt s(m_db, sql.c_str());
    s.text(1, account).text(2, folder);
    if (!search.empty()) {
        std::string pattern = "%";
        for (const char c : search) {
            if (c == '%' || c == '_' || c == '\\')
                pattern += '\\';
            pattern += c;
        }
        s.text(3, pattern + "%");
    }
    while (s.step()) {
        MessageRow m;
        readMessage(s, m);
        out.push_back(std::move(m));
    }
    return out;
}

namespace {
// "id, account, ..." -> "m.id, m.account, ..." para consultas con JOIN.
std::string prefixedColumns()
{
    std::string out = "m.";
    for (const char* c = kMessageColumns; *c; ++c) {
        out += *c;
        if (*c == ',' && c[1] == ' ') {
            out += ' ';
            ++c;
            out += "m.";
        }
    }
    return out;
}

std::string likePattern(const std::string& search)
{
    std::string pattern = "%";
    for (const char c : search) {
        if (c == '%' || c == '_' || c == '\\')
            pattern += '\\';
        pattern += c;
    }
    return pattern + "%";
}

const char* kSearchClause = " AND (m.subject LIKE ?2 ESCAPE '\\' OR m.from_name LIKE ?2 ESCAPE '\\' OR m.from_email LIKE ?2 "
                            "ESCAPE '\\' OR m.body_text LIKE ?2 ESCAPE '\\' OR m.preview LIKE ?2 ESCAPE '\\')";
} // namespace

std::vector<MessageRow> Database::messagesForRole(FolderRole role, const std::string& search, int limit)
{
    std::lock_guard lock(m_mutex);
    std::vector<MessageRow> out;
    std::string sql = "SELECT " + prefixedColumns()
                      + " FROM messages m JOIN folders f ON f.account=m.account AND f.path=m.folder WHERE f.role=?1";
    if (!search.empty())
        sql += kSearchClause;
    sql += " ORDER BY m.date DESC, m.uid DESC LIMIT " + std::to_string(limit);
    Stmt s(m_db, sql.c_str());
    s.integer(1, int(role));
    if (!search.empty())
        s.text(2, likePattern(search));
    while (s.step()) {
        MessageRow m;
        readMessage(s, m);
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<MessageRow> Database::flaggedMessages(const std::string& search, int limit)
{
    std::lock_guard lock(m_mutex);
    std::vector<MessageRow> out;
    // la Papelera no cuenta: lo destacado que se borro ya no esta "destacado" para el usuario
    std::string sql = "SELECT " + prefixedColumns()
                      + " FROM messages m LEFT JOIN folders f ON f.account=m.account AND f.path=m.folder "
                        "WHERE (m.flags & 2) != 0 AND COALESCE(f.role, 0) != ?1";
    if (!search.empty())
        sql += kSearchClause;
    sql += " ORDER BY m.date DESC, m.uid DESC LIMIT " + std::to_string(limit);
    Stmt s(m_db, sql.c_str());
    s.integer(1, int(FolderRole::Trash));
    if (!search.empty())
        s.text(2, likePattern(search));
    while (s.step()) {
        MessageRow m;
        readMessage(s, m);
        out.push_back(std::move(m));
    }
    return out;
}

int Database::unreadCountForRole(FolderRole role)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "SELECT COUNT(*) FROM messages m JOIN folders f ON f.account=m.account AND f.path=m.folder "
                 "WHERE f.role=?1 AND (m.flags & 1)=0");
    s.integer(1, int(role));
    return s.step() ? int(s.i(0)) : 0;
}

bool Database::message(int64_t id, MessageRow& out)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, (std::string("SELECT ") + kMessageColumns + " FROM messages WHERE id=?").c_str());
    s.integer(1, id);
    if (!s.step())
        return false;
    readMessage(s, out);
    return true;
}

void Database::setFlags(int64_t id, int flags)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "UPDATE messages SET flags=? WHERE id=?");
    s.integer(1, flags).integer(2, id).run();
}

void Database::removeMessage(int64_t id)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "DELETE FROM messages WHERE id=?");
    s.integer(1, id).run();
}

void Database::storeBody(int64_t id, const ParsedMessage& p)
{
    std::lock_guard lock(m_mutex);
    sqlite3_exec(m_db, "BEGIN", nullptr, nullptr, nullptr);
    Stmt s(m_db, "UPDATE messages SET body_text=?, body_html=?, body_fetched=1, has_attachments=?, "
                 "preview=CASE WHEN ? != '' THEN ? ELSE preview END WHERE id=?");
    const std::string preview = previewFromText(p.text);
    s.text(1, p.text).text(2, p.html).integer(3, p.attachments.empty() ? 0 : 1).text(4, preview).text(5, preview)
        .integer(6, id).run();
    Stmt d(m_db, "DELETE FROM attachments WHERE message_id=?");
    d.integer(1, id).run();
    int index = 0;
    for (const Attachment& a : p.attachments) {
        Stmt ins(m_db, "INSERT INTO attachments(message_id,idx,filename,content_type,size) VALUES(?,?,?,?,?)");
        ins.integer(1, id).integer(2, index++).text(3, a.filename).text(4, a.contentType)
            .integer(5, int64_t(a.data.size())).run();
    }
    sqlite3_exec(m_db, "COMMIT", nullptr, nullptr, nullptr);
}

bool Database::body(int64_t id, StoredBody& out)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "SELECT body_text, body_html, body_fetched FROM messages WHERE id=?");
    s.integer(1, id);
    if (!s.step() || s.i(2) == 0)
        return false;
    out.text = s.s(0);
    out.html = s.s(1);
    out.attachments.clear();
    Stmt a(m_db, "SELECT idx, filename, content_type, size FROM attachments WHERE message_id=? ORDER BY idx");
    a.integer(1, id);
    while (a.step())
        out.attachments.push_back({int(a.i(0)), a.s(1), a.s(2), size_t(a.i(3))});
    return true;
}

int64_t Database::insertLocalMessage(const std::string& account, const std::string& folder,
                                     const std::string& raw, int flags, int64_t fallbackDate)
{
    const ParsedMessage p = parseHeaders(raw);
    const Address from = p.from.empty() ? Address{} : p.from.front();
    const std::string preview = makePreview(std::string_view(raw).substr(0, 65536));
    std::lock_guard lock(m_mutex);
    Stmt next(m_db, "SELECT COALESCE(MAX(uid),0)+1 FROM messages WHERE account=?");
    next.text(1, account);
    const int64_t uid = next.step() ? next.i(0) : 1;
    Stmt s(m_db, "INSERT INTO messages(account,folder,uid,from_name,from_email,to_list,cc_list,subject,date,"
                 "message_id,in_reply_to,refs,flags,size,raw,preview) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    s.text(1, account).text(2, folder).integer(3, uid).text(4, from.name).text(5, from.email)
        .text(6, joinAddresses(p.to)).text(7, joinAddresses(p.cc)).text(8, p.subject)
        .integer(9, p.date ? p.date : fallbackDate).text(10, p.messageId).text(11, p.inReplyTo)
        .text(12, p.references).integer(13, flags).integer(14, int64_t(raw.size())).blob(15, raw).text(16, preview).run();
    return sqlite3_last_insert_rowid(m_db);
}

bool Database::rawMessage(int64_t id, std::string& raw)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "SELECT raw FROM messages WHERE id=? AND raw IS NOT NULL");
    s.integer(1, id);
    if (!s.step())
        return false;
    raw = s.blobAt(0);
    return true;
}

void Database::moveToFolder(int64_t id, const std::string& folder)
{
    std::lock_guard lock(m_mutex);
    Stmt account(m_db, "SELECT account FROM messages WHERE id=?");
    account.integer(1, id);
    if (!account.step())
        return;
    const std::string acct = account.s(0);
    Stmt next(m_db, "SELECT COALESCE(MAX(uid),0)+1 FROM messages WHERE account=?");
    next.text(1, acct);
    const int64_t uid = next.step() ? next.i(0) : 1;
    Stmt s(m_db, "UPDATE messages SET folder=?, uid=? WHERE id=?");
    s.text(1, folder).integer(2, uid).integer(3, id).run();
}

std::set<std::string> Database::popSeen(const std::string& account)
{
    std::lock_guard lock(m_mutex);
    std::set<std::string> out;
    Stmt s(m_db, "SELECT uidl FROM pop_seen WHERE account=?");
    s.text(1, account);
    while (s.step())
        out.insert(s.s(0));
    return out;
}

void Database::markPopSeen(const std::string& account, const std::string& uidl)
{
    std::lock_guard lock(m_mutex);
    Stmt s(m_db, "INSERT OR IGNORE INTO pop_seen(account, uidl) VALUES(?,?)");
    s.text(1, account).text(2, uidl).run();
}

void Database::removeAccount(const std::string& account)
{
    std::lock_guard lock(m_mutex);
    Stmt seen(m_db, "DELETE FROM pop_seen WHERE account=?");
    seen.text(1, account).run();
    Stmt m(m_db, "DELETE FROM messages WHERE account=?");
    m.text(1, account).run();
    Stmt f(m_db, "DELETE FROM folders WHERE account=?");
    f.text(1, account).run();
}

} // namespace mailcore
