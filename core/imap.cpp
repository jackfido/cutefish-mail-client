#include "imap.h"

#include <utility>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "errors.h"
#include "hints.h"
#include "i18n.h"
#include "log.h"
#include "mime.h"

namespace mailcore {

namespace {

std::string upper(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return char(std::toupper(c)); });
    return text;
}

std::string lowerStr(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

int parseFlags(const std::string& list)
{
    int flags = 0;
    const std::string u = upper(list);
    if (u.find("\\SEEN") != std::string::npos) flags |= FlagSeen;
    if (u.find("\\FLAGGED") != std::string::npos) flags |= FlagFlagged;
    if (u.find("\\ANSWERED") != std::string::npos) flags |= FlagAnswered;
    if (u.find("\\DELETED") != std::string::npos) flags |= FlagDeleted;
    if (u.find("\\DRAFT") != std::string::npos) flags |= FlagDraft;
    return flags;
}

// Valor numerico que sigue a `key ` (por ejemplo "UID 12").
bool numberAfter(const std::string& line, const std::string& key, uint32_t& value)
{
    size_t pos = 0;
    while ((pos = line.find(key, pos)) != std::string::npos) {
        const bool boundaryBefore = pos == 0 || !std::isalnum(static_cast<unsigned char>(line[pos - 1]));
        const size_t after = pos + key.size();
        if (boundaryBefore && after < line.size() && line[after] == ' ') {
            value = uint32_t(std::strtoul(line.c_str() + after + 1, nullptr, 10));
            return true;
        }
        pos = after;
    }
    return false;
}

std::string flagsInParens(const std::string& line)
{
    const size_t f = line.find("FLAGS (");
    if (f == std::string::npos)
        return {};
    const size_t end = line.find(')', f);
    return end == std::string::npos ? std::string() : line.substr(f + 7, end - f - 7);
}

// Elementos que se piden en cada sincronizacion de cabeceras.
constexpr const char* kHeaderItems =
    "(UID FLAGS INTERNALDATE RFC822.SIZE "
    "BODY.PEEK[HEADER.FIELDS (FROM TO CC REPLY-TO SUBJECT DATE MESSAGE-ID IN-REPLY-TO REFERENCES "
    "MIME-VERSION CONTENT-TYPE CONTENT-TRANSFER-ENCODING)] BODY.PEEK[TEXT]<0.4096>)";

// Un bloque de cabeceras empieza por "Nombre:" (From:, Received:, Mime-Version:, ...).
bool looksLikeHeaderBlock(const std::string& text)
{
    size_t pos = 0;
    while (pos < text.size() && (text[pos] == '\r' || text[pos] == '\n'))
        ++pos;
    for (size_t i = pos; i < text.size() && i - pos < 78; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == ':')
            return i > pos;
        if (!(std::isalnum(c) || c == '-' || c == '_'))
            return false;
    }
    return false;
}

} // namespace

// --- UTF-7 modificado ------------------------------------------------------

std::string utf7Decode(const std::string& in)
{
    static const std::string b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+,";
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '&') {
            out += in[i];
            continue;
        }
        const size_t end = in.find('-', i);
        if (end == std::string::npos) {
            out += in.substr(i);
            break;
        }
        if (end == i + 1) {
            out += '&';
            i = end;
            continue;
        }
        std::vector<uint16_t> units;
        uint32_t buffer = 0;
        int bits = 0;
        for (size_t j = i + 1; j < end; ++j) {
            const size_t v = b64.find(in[j]);
            if (v == std::string::npos)
                continue;
            buffer = (buffer << 6) | uint32_t(v);
            bits += 6;
            if (bits >= 16) {
                bits -= 16;
                units.push_back(uint16_t((buffer >> bits) & 0xFFFF));
            }
        }
        for (size_t k = 0; k < units.size(); ++k) {
            uint32_t cp = units[k];
            if (cp >= 0xD800 && cp < 0xDC00 && k + 1 < units.size()) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (units[++k] - 0xDC00);
            }
            if (cp < 0x80) out += char(cp);
            else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
            else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        }
        i = end;
    }
    return out;
}

std::string utf7Encode(const std::string& in)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+,";
    std::string out;
    std::vector<uint16_t> pending;
    auto flush = [&] {
        if (pending.empty())
            return;
        out += '&';
        uint32_t buffer = 0;
        int bits = 0;
        for (const uint16_t u : pending) {
            buffer = (buffer << 16) | u;
            bits += 16;
            while (bits >= 6) {
                bits -= 6;
                out += b64[(buffer >> bits) & 63];
            }
        }
        if (bits > 0)
            out += b64[(buffer << (6 - bits)) & 63];
        out += '-';
        pending.clear();
    };
    for (size_t i = 0; i < in.size();) {
        const uint8_t c = uint8_t(in[i]);
        if (c >= 0x20 && c < 0x7F) {
            flush();
            if (c == '&') out += "&-";
            else out += char(c);
            ++i;
            continue;
        }
        uint32_t cp;
        int len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
        else { cp = c & 0x07; len = 4; }
        for (int k = 1; k < len && i + k < in.size(); ++k)
            cp = (cp << 6) | (uint8_t(in[i + k]) & 0x3F);
        i += size_t(len);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            pending.push_back(uint16_t(0xD800 + (cp >> 10)));
            pending.push_back(uint16_t(0xDC00 + (cp & 0x3FF)));
        } else {
            pending.push_back(uint16_t(cp));
        }
    }
    flush();
    return out;
}

// --- conexion ---------------------------------------------------------------

std::string ImapClient::quote(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        if (c == '\r' || c == '\n')
            continue;
        out += c;
    }
    return out + "\"";
}

void ImapClient::parseCapability(const std::string& line)
{
    m_capabilities.clear();
    std::string token;
    for (const char c : line + " ") {
        if (c == ' ') {
            if (!token.empty())
                m_capabilities.push_back(upper(token));
            token.clear();
        } else {
            token += c;
        }
    }
}

bool ImapClient::hasCapability(const std::string& name) const
{
    return std::find(m_capabilities.begin(), m_capabilities.end(), upper(name)) != m_capabilities.end();
}

bool ImapClient::readResponse(const std::string& tag, Response& response, std::string& error)
{
    for (;;) {
        std::string line;
        if (!m_socket.readLine(line)) {
            error = connectionLostMessage("IMAP");
            return false;
        }
        if (line.rfind(tag + " ", 0) == 0) {
            const std::string rest = line.substr(tag.size() + 1);
            response.ok = upper(rest).rfind("OK", 0) == 0;
            response.status = rest;
            return true;
        }
        Untagged u;
        // acumular literales {n}
        for (;;) {
            const size_t brace = line.rfind('{');
            if (!line.empty() && line.back() == '}' && brace != std::string::npos) {
                const size_t count = size_t(std::strtoul(line.c_str() + brace + 1, nullptr, 10));
                std::string literal;
                if (!m_socket.readExact(count, literal)) {
                    error = connectionLostMessage("IMAP");
                    return false;
                }
                u.literals.push_back(std::move(literal));
                line = line.substr(0, brace) + "\x01";
                std::string rest;
                if (!m_socket.readLine(rest)) {
                    error = connectionLostMessage("IMAP");
                    return false;
                }
                line += rest;
                continue;
            }
            break;
        }
        u.line = std::move(line);
        response.untagged.push_back(std::move(u));
    }
}

bool ImapClient::command(const std::string& text, Response& response, std::string& error)
{
    const std::string tag = "A" + std::to_string(++m_tagCounter);
    const bool secret = text.rfind("LOGIN ", 0) == 0;
    logLine("imap", "> " + tag + " " + (secret ? std::string("LOGIN ****") : text.substr(0, 120)));
    if (!m_socket.writeAll(tag + " " + text + "\r\n")) {
        error = cannotSendMessage("IMAP");
        return false;
    }
    if (!readResponse(tag, response, error)) {
        logLine("imap", "< " + error);
        return false;
    }
    logLine("imap", "< " + tag + " " + response.status.substr(0, 160));
    return true;
}

bool ImapClient::connect(const ImapOptions& options, std::string& error)
{
    m_capabilities.clear();
    m_tagCounter = 0;
    m_host = options.host;
    if (!m_socket.connect(options.host, options.port, options.security,
                          options.acceptInvalidCertificate, error))
        return false;
    std::string greeting;
    if (!m_socket.readLine(greeting) || greeting.rfind("* ", 0) != 0) {
        if (greeting.rfind("+OK", 0) == 0)
            error = tr("That port belongs to POP3 (\"%1\"), but this client is using IMAP. "
                       "Change the port to 993 (SSL/TLS) or 143 (STARTTLS); POP3 uses 995 and 110.",
                       {greeting.substr(0, 60)});
        else if (greeting.rfind("220", 0) == 0)
            error = tr("That port belongs to SMTP (sending), not IMAP. To receive mail use 993 (SSL/TLS) or 143 (STARTTLS).");
        else
            error = tr("Unexpected response from the IMAP server: \"%1\". "
                       "Check that the port and the security type match (993 = SSL/TLS, 143 = STARTTLS).",
                       {greeting.substr(0, 80)});
        logLine("imap", error);
        m_socket.close();
        return false;
    }
    Response response;
    if (!command("CAPABILITY", response, error))
        return false;
    for (const Untagged& u : response.untagged)
        if (upper(u.line).rfind("* CAPABILITY", 0) == 0)
            parseCapability(u.line.substr(12));

    if (options.security == Security::StartTls) {
        if (!hasCapability("STARTTLS")) {
            error = tr("The server does not support STARTTLS");
            m_socket.close();
            return false;
        }
        Response tls;
        if (!command("STARTTLS", tls, error))
            return false;
        if (!tls.ok) {
            error = tr("STARTTLS was rejected: %1", {tls.status});
            m_socket.close();
            return false;
        }
        if (!m_socket.startTls(error))
            return false;
        Response caps;
        if (!command("CAPABILITY", caps, error))
            return false;
        for (const Untagged& u : caps.untagged)
            if (upper(u.line).rfind("* CAPABILITY", 0) == 0)
                parseCapability(u.line.substr(12));
    }
    if (!m_socket.isEncrypted() && !options.allowPlaintextLogin) {
        error = tr("The connection is not encrypted; refusing to send the password");
        m_socket.close();
        return false;
    }
    return true;
}

bool ImapClient::login(const std::string& user, const std::string& password, std::string& error)
{
    Response response;
    if (!command("LOGIN " + quote(user) + " " + quote(password), response, error))
        return false;
    if (!response.ok) {
        error = tr("Authentication rejected by the server (%1). %2", {response.status, authenticationHint(m_host)});
        return false;
    }
    for (const Untagged& u : response.untagged)
        if (upper(u.line).rfind("* CAPABILITY", 0) == 0)
            parseCapability(u.line.substr(12));
    const size_t cap = response.status.find("[CAPABILITY ");
    if (cap != std::string::npos)
        parseCapability(response.status.substr(cap + 12, response.status.find(']', cap) - cap - 12));
    return true;
}

void ImapClient::logout()
{
    if (m_socket.isOpen()) {
        Response response;
        std::string ignored;
        command("LOGOUT", response, ignored);
    }
    m_socket.close();
}

bool ImapClient::listFolders(std::vector<ImapFolder>& out, std::string& error)
{
    Response response;
    if (!command("LIST \"\" \"*\"", response, error))
        return false;
    if (!response.ok) {
        error = tr("LIST failed: %1", {response.status});
        return false;
    }
    out.clear();
    for (const Untagged& u : response.untagged) {
        if (upper(u.line).rfind("* LIST ", 0) != 0)
            continue;
        const size_t open = u.line.find('(');
        const size_t close = u.line.find(')', open);
        if (open == std::string::npos || close == std::string::npos)
            continue;
        const std::string attrs = upper(u.line.substr(open + 1, close - open - 1));
        size_t pos = close + 1;
        auto skipSpace = [&] { while (pos < u.line.size() && u.line[pos] == ' ') ++pos; };
        auto token = [&]() -> std::string {
            skipSpace();
            if (pos >= u.line.size()) return {};
            if (u.line[pos] == '"') {
                std::string t;
                for (++pos; pos < u.line.size() && u.line[pos] != '"'; ++pos) {
                    if (u.line[pos] == '\\' && pos + 1 < u.line.size()) ++pos;
                    t += u.line[pos];
                }
                ++pos;
                return t;
            }
            if (u.line[pos] == '\x01') {
                ++pos;
                return u.literals.empty() ? std::string() : u.literals[0];
            }
            const size_t end = u.line.find(' ', pos);
            std::string t = u.line.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            pos = end == std::string::npos ? u.line.size() : end;
            return t;
        };
        ImapFolder folder;
        folder.delimiter = token();
        if (folder.delimiter == "NIL")
            folder.delimiter.clear();
        folder.path = utf7Decode(token());
        if (folder.path.empty())
            continue;
        folder.selectable = attrs.find("\\NOSELECT") == std::string::npos;
        if (attrs.find("\\SENT") != std::string::npos) folder.role = FolderRole::Sent;
        else if (attrs.find("\\DRAFTS") != std::string::npos) folder.role = FolderRole::Drafts;
        else if (attrs.find("\\TRASH") != std::string::npos) folder.role = FolderRole::Trash;
        else if (attrs.find("\\JUNK") != std::string::npos) folder.role = FolderRole::Junk;
        else if (attrs.find("\\ARCHIVE") != std::string::npos) folder.role = FolderRole::Archive;
        if (folder.role == FolderRole::None) { // heuristica por nombre
            const std::string n = lowerStr(folder.path);
            if (upper(folder.path) == "INBOX") folder.role = FolderRole::Inbox;
            else if (n.find("sent") != std::string::npos || n.find("enviad") != std::string::npos) folder.role = FolderRole::Sent;
            else if (n.find("draft") != std::string::npos || n.find("borrador") != std::string::npos) folder.role = FolderRole::Drafts;
            else if (n.find("trash") != std::string::npos || n.find("papelera") != std::string::npos || n.find("deleted") != std::string::npos) folder.role = FolderRole::Trash;
            else if (n.find("junk") != std::string::npos || n.find("spam") != std::string::npos) folder.role = FolderRole::Junk;
        }
        if (upper(folder.path) == "INBOX")
            folder.role = FolderRole::Inbox;
        out.push_back(std::move(folder));
    }
    return true;
}

bool ImapClient::select(const std::string& folder, SelectInfo& info, std::string& error)
{
    Response response;
    if (!command("SELECT " + quote(utf7Encode(folder)), response, error))
        return false;
    if (!response.ok) {
        error = tr("Could not open the folder: %1", {response.status});
        return false;
    }
    info = {};
    for (const Untagged& u : response.untagged) {
        uint32_t v = 0;
        if (u.line.find(" EXISTS") != std::string::npos)
            info.exists = uint32_t(std::strtoul(u.line.c_str() + 2, nullptr, 10));
        const size_t uv = u.line.find("[UIDVALIDITY ");
        if (uv != std::string::npos)
            info.uidValidity = uint32_t(std::strtoul(u.line.c_str() + uv + 13, nullptr, 10));
        const size_t un = u.line.find("[UIDNEXT ");
        if (un != std::string::npos)
            info.uidNext = uint32_t(std::strtoul(u.line.c_str() + un + 9, nullptr, 10));
        (void)v;
    }
    return true;
}

/*
Se sustituye ya que en algunas cuentas gmail agregaba correos sin informacion, solo con el body
void ImapClient::parseFetchHeaders(const Untagged& u, ImapHeaderInfo& info)
{
    numberAfter(u.line, "UID", info.uid);
    numberAfter(u.line, "RFC822.SIZE", info.size);
    info.flags = parseFlags(flagsInParens(u.line));
    const size_t internal = u.line.find("INTERNALDATE \"");
    if (internal != std::string::npos) {
        const size_t end = u.line.find('"', internal + 14);
        info.internalDate = parseDate(u.line.substr(internal + 14, end - internal - 14));
    }
    if (!u.literals.empty())
        info.rawHeaders = u.literals[0];
    if (u.literals.size() > 1)
        info.partialText = u.literals[1];
}
*/

void ImapClient::parseFetchHeaders(const Untagged& u, ImapHeaderInfo& info)
{
    numberAfter(u.line, "UID", info.uid);
    numberAfter(u.line, "RFC822.SIZE", info.size);
    info.flags = parseFlags(flagsInParens(u.line));
    const size_t internal = u.line.find("INTERNALDATE \"");
    if (internal != std::string::npos) {
        const size_t end = u.line.find('"', internal + 14);
        info.internalDate = parseDate(u.line.substr(internal + 14, end - internal - 14));
    }

    // En u.line queda un \x01 en el sitio de cada literal y u.literals los guarda en el
    // orden de llegada. El nombre del elemento que precede a cada \x01 dice que es
    // (BODY[HEADER.FIELDS ...] o BODY[TEXT]): no se puede suponer el orden del pedido,
    // porque algunos servidores lo cambian y entonces las cabeceras se guardaban como
    // cuerpo (el correo aparecia como "(sin asunto)" y sin remitente).
    std::string headers;
    std::string text;
    size_t pos = 0;
    for (size_t k = 0; k < u.literals.size(); ++k) {
        const size_t mark = u.line.find('\x01', pos);
        if (mark == std::string::npos)
            break;
        const std::string chunk = upper(u.line.substr(pos, mark - pos));
        if (chunk.find("HEADER") != std::string::npos)
            headers = u.literals[k];
        else if (chunk.find("TEXT") != std::string::npos)
            text = u.literals[k];
        pos = mark + 1;
    }
    // Si el servidor uso nombres que no reconocemos, volver al orden pedido.
    if (headers.empty() && text.empty() && !u.literals.empty()) {
        headers = u.literals[0];
        if (u.literals.size() > 1)
            text = u.literals[1];
    }
    // Red de seguridad: si el primer literal no es un bloque de cabeceras y el otro si,
    // estan intercambiados.
    if (!looksLikeHeaderBlock(headers) && looksLikeHeaderBlock(text)
        && (text.find("\r\n\r\n") != std::string::npos || text.find("\n\n") != std::string::npos))
        headers.swap(text);
    info.rawHeaders = std::move(headers);
    info.partialText = std::move(text);
}

bool ImapClient::fetchHeaderSet(const std::string& uidSet, std::vector<ImapHeaderInfo>& out,
                                std::string& error)
{
    Response response;
    if (!command("UID FETCH " + uidSet + " " + kHeaderItems, response, error))
        return false;
    if (!response.ok) {
        error = tr("FETCH failed: %1", {response.status});
        return false;
    }
    for (const Untagged& u : response.untagged) {
        if (u.line.find(" FETCH ") == std::string::npos)
            continue;
        ImapHeaderInfo info;
        parseFetchHeaders(u, info);
        if (!info.uid)
            continue;
        if (!looksLikeHeaderBlock(info.rawHeaders))
            logLine("imap", "UID " + std::to_string(info.uid) + ": FETCH sin cabeceras utilizables ("
                                + std::to_string(u.literals.size()) + " literales, primero con "
                                + std::to_string(u.literals.empty() ? 0 : u.literals[0].size()) + " bytes)");
        out.push_back(std::move(info));
    }
    return true;
}

bool ImapClient::fetchHeaders(uint32_t fromUid, uint32_t toUid, std::vector<ImapHeaderInfo>& out,
                              std::string& error)
{
    return fetchHeaderSet(std::to_string(fromUid) + ":" + (toUid ? std::to_string(toUid) : "*"), out, error);
}

/*
Sustituida por el mismo error de correos solo con body
bool ImapClient::fetchHeaders(uint32_t fromUid, uint32_t toUid, std::vector<ImapHeaderInfo>& out,
                              std::string& error)
{
    const std::string range = std::to_string(fromUid) + ":" + (toUid ? std::to_string(toUid) : "*");
    Response response;
    if (!command("UID FETCH " + range
                     + " (UID FLAGS INTERNALDATE RFC822.SIZE BODY.PEEK[HEADER.FIELDS (FROM TO CC REPLY-TO SUBJECT DATE MESSAGE-ID IN-REPLY-TO REFERENCES MIME-VERSION CONTENT-TYPE CONTENT-TRANSFER-ENCODING)] BODY.PEEK[TEXT]<0.4096>)",
                 response, error))
        return false;
    if (!response.ok) {
        error = tr("FETCH failed: %1", {response.status});
        return false;
    }
    for (const Untagged& u : response.untagged) {
        if (u.line.find(" FETCH ") == std::string::npos)
            continue;
        ImapHeaderInfo info;
        parseFetchHeaders(u, info);
        if (info.uid)
            out.push_back(std::move(info));
    }
    return true;
}
*/

bool ImapClient::fetchLatestHeaders(uint32_t count, uint32_t exists, std::vector<ImapHeaderInfo>& out,
                                    std::string& error)
{
    if (exists == 0)
        return true;
    const uint32_t first = exists > count ? exists - count + 1 : 1;
    Response response;
    /*
    if (!command("FETCH " + std::to_string(first) + ":" + std::to_string(exists)
                     + " (UID FLAGS INTERNALDATE RFC822.SIZE BODY.PEEK[HEADER.FIELDS (FROM TO CC REPLY-TO SUBJECT DATE MESSAGE-ID IN-REPLY-TO REFERENCES MIME-VERSION CONTENT-TYPE CONTENT-TRANSFER-ENCODING)] BODY.PEEK[TEXT]<0.4096>)",
                 response, error))
        return false;
    */
    if (!command("FETCH " + std::to_string(first) + ":" + std::to_string(exists) + " " + kHeaderItems,
                 response, error))
        return false;
    if (!response.ok) {
        error = tr("FETCH failed: %1", {response.status});
        return false;
    }
    for (const Untagged& u : response.untagged) {
        if (u.line.find(" FETCH ") == std::string::npos)
            continue;
        ImapHeaderInfo info;
        parseFetchHeaders(u, info);
        if (info.uid)
            out.push_back(std::move(info));
    }
    return true;
}

bool ImapClient::fetchFlags(uint32_t fromUid, uint32_t toUid, std::vector<std::pair<uint32_t, int>>& out,
                            std::string& error)
{
    Response response;
    if (!command("UID FETCH " + std::to_string(fromUid) + ":" + std::to_string(toUid) + " (UID FLAGS)",
                 response, error))
        return false;
    if (!response.ok) {
        error = tr("FETCH failed: %1", {response.status});
        return false;
    }
    for (const Untagged& u : response.untagged) {
        uint32_t uid = 0;
        if (u.line.find(" FETCH ") != std::string::npos && numberAfter(u.line, "UID", uid))
            out.emplace_back(uid, parseFlags(flagsInParens(u.line)));
    }
    return true;
}

bool ImapClient::fetchRaw(uint32_t uid, std::string& raw, std::string& error)
{
    Response response;
    if (!command("UID FETCH " + std::to_string(uid) + " (BODY.PEEK[])", response, error))
        return false;
    if (!response.ok) {
        error = tr("FETCH failed: %1", {response.status});
        return false;
    }
    for (const Untagged& u : response.untagged) {
        if (u.line.find(" FETCH ") != std::string::npos && !u.literals.empty()) {
            raw = u.literals[0];
            return true;
        }
    }
    error = tr("The server did not return the message");
    return false;
}

bool ImapClient::setFlag(uint32_t uid, MessageFlag flag, bool on, std::string& error)
{
    const char* name = flag == FlagSeen       ? "\\Seen"
                       : flag == FlagFlagged  ? "\\Flagged"
                       : flag == FlagAnswered ? "\\Answered"
                       : flag == FlagDeleted  ? "\\Deleted"
                                              : "\\Draft";
    Response response;
    if (!command("UID STORE " + std::to_string(uid) + (on ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (")
                     + name + ")",
                 response, error))
        return false;
    if (!response.ok)
        error = tr("STORE failed: %1", {response.status});
    return response.ok;
}

bool ImapClient::deleteMessage(uint32_t uid, std::string& error)
{
    if (!setFlag(uid, FlagDeleted, true, error))
        return false;
    Response response;
    const std::string cmd = hasCapability("UIDPLUS") ? "UID EXPUNGE " + std::to_string(uid) : "EXPUNGE";
    if (!command(cmd, response, error))
        return false;
    if (!response.ok)
        error = tr("EXPUNGE failed: %1", {response.status});
    return response.ok;
}

bool ImapClient::moveMessage(uint32_t uid, const std::string& destination, std::string& error)
{
    Response response;
    if (hasCapability("MOVE")) {
        if (!command("UID MOVE " + std::to_string(uid) + " " + quote(utf7Encode(destination)), response, error))
            return false;
        if (!response.ok)
            error = tr("MOVE failed: %1", {response.status});
        return response.ok;
    }
    if (!command("UID COPY " + std::to_string(uid) + " " + quote(utf7Encode(destination)), response, error))
        return false;
    if (!response.ok) {
        error = tr("COPY failed: %1", {response.status});
        return false;
    }
    return deleteMessage(uid, error);
}

bool ImapClient::append(const std::string& folder, const std::string& rawMessage, int flags,
                        std::string& error)
{
    std::string flagText;
    if (flags & FlagSeen) flagText += "\\Seen ";
    if (flags & FlagDraft) flagText += "\\Draft ";
    if (!flagText.empty())
        flagText.pop_back();

    const std::string tag = "A" + std::to_string(++m_tagCounter);
    const std::string head = tag + " APPEND " + quote(utf7Encode(folder)) + " (" + flagText + ") {"
                             + std::to_string(rawMessage.size()) + "}\r\n";
    if (!m_socket.writeAll(head)) {
        error = tr("Could not send the APPEND command");
        return false;
    }
    std::string line;
    if (!m_socket.readLine(line) || line.rfind("+", 0) != 0) {
        error = tr("The server rejected APPEND: %1", {line});
        return false;
    }
    if (!m_socket.writeAll(rawMessage) || !m_socket.writeAll("\r\n")) {
        error = tr("Could not send the message");
        return false;
    }
    Response response;
    if (!readResponse(tag, response, error))
        return false;
    if (!response.ok)
        error = tr("APPEND failed: %1", {response.status});
    return response.ok;
}
} // namespace mailcore
