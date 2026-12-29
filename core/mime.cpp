#include "mime.h"

#include <cstdio>
#include <utility>
#include <iconv.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <map>
#include <random>

namespace mailcore {

namespace {

std::string lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

std::string trim(std::string_view text)
{
    size_t b = 0, e = text.size();
    while (b < e && std::isspace(static_cast<unsigned char>(text[b])))
        ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(text[e - 1])))
        --e;
    return std::string(text.substr(b, e - b));
}

std::string convertToUtf8(const std::string& charset, const std::string& data)
{
    const std::string cs = lower(charset);
    if (cs.empty() || cs == "utf-8" || cs == "utf8" || cs == "us-ascii" || cs == "ascii")
        return data;
    iconv_t cd = iconv_open("UTF-8//TRANSLIT", cs.c_str());
    if (cd == reinterpret_cast<iconv_t>(-1))
        return data;
    std::string out;
    out.resize(data.size() * 4 + 16);
    char* in = const_cast<char*>(data.data());
    size_t inLeft = data.size();
    char* outPtr = out.data();
    size_t outLeft = out.size();
    while (inLeft > 0) {
        if (iconv(cd, &in, &inLeft, &outPtr, &outLeft) == size_t(-1)) {
            if (inLeft > 0) { // byte invalido: saltarlo
                ++in;
                --inLeft;
                continue;
            }
            break;
        }
    }
    iconv_close(cd);
    out.resize(out.size() - outLeft);
    return out;
}

int hexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string decodeQuotedPrintable(std::string_view in, bool headerMode)
{
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '_' && headerMode) {
            out += ' ';
        } else if (c == '=' && i + 1 < in.size() && (in[i + 1] == '\r' || in[i + 1] == '\n')) {
            ++i; // salto de linea suave
            if (in[i] == '\r' && i + 1 < in.size() && in[i + 1] == '\n')
                ++i;
        } else if (c == '=' && i + 2 < in.size() + 0 && hexValue(in[i + 1]) >= 0
                   && hexValue(in[i + 2]) >= 0) {
            out += char(hexValue(in[i + 1]) * 16 + hexValue(in[i + 2]));
            i += 2;
        } else {
            out += c;
        }
    }
    return out;
}

struct Header
{
    std::string name; // en minusculas
    std::string value; // desdoblado
};

struct Entity
{
    std::vector<Header> headers;
    std::string body;

    std::string header(const std::string& name) const
    {
        for (const Header& h : headers)
            if (h.name == name)
                return h.value;
        return {};
    }
};

Entity splitEntity(std::string_view raw)
{
    Entity entity;
    size_t headerEnd = raw.find("\r\n\r\n");
    size_t sepLen = 4;
    const size_t lf = raw.find("\n\n");
    if (headerEnd == std::string_view::npos || (lf != std::string_view::npos && lf < headerEnd)) {
        headerEnd = lf;
        sepLen = 2;
    }
    std::string_view head = headerEnd == std::string_view::npos ? raw : raw.substr(0, headerEnd);
    if (headerEnd != std::string_view::npos)
        entity.body = std::string(raw.substr(headerEnd + sepLen));

    size_t pos = 0;
    while (pos < head.size()) {
        size_t eol = head.find('\n', pos);
        if (eol == std::string_view::npos)
            eol = head.size();
        std::string line(head.substr(pos, eol - pos));
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        pos = eol + 1;
        if (line.empty())
            continue;
        if ((line[0] == ' ' || line[0] == '\t') && !entity.headers.empty()) {
            entity.headers.back().value += ' ' + trim(line);
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        entity.headers.push_back({lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1))});
    }
    return entity;
}

struct ContentType
{
    std::string type = "text/plain";
    std::map<std::string, std::string> params;
};

std::string percentDecode(std::string_view in)
{
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() + 0 && hexValue(in[i + 1]) >= 0 && hexValue(in[i + 2]) >= 0) {
            out += char(hexValue(in[i + 1]) * 16 + hexValue(in[i + 2]));
            i += 2;
        } else {
            out += in[i];
        }
    }
    return out;
}

// "text/plain; charset=utf-8; name*=utf-8''x" -> tipo + parametros
ContentType parseContentType(const std::string& value)
{
    ContentType ct;
    if (value.empty())
        return ct;
    size_t pos = value.find(';');
    ct.type = lower(trim(value.substr(0, pos)));
    while (pos != std::string::npos) {
        size_t next = pos + 1;
        // buscar el siguiente ';' fuera de comillas
        bool quoted = false;
        size_t end = next;
        for (; end < value.size(); ++end) {
            if (value[end] == '"')
                quoted = !quoted;
            else if (value[end] == ';' && !quoted)
                break;
        }
        const std::string part = value.substr(next, end - next);
        const size_t eq = part.find('=');
        if (eq != std::string::npos) {
            std::string key = lower(trim(part.substr(0, eq)));
            std::string val = trim(part.substr(eq + 1));
            if (val.size() >= 2 && val.front() == '"' && val.back() == '"')
                val = val.substr(1, val.size() - 2);
            if (!key.empty() && key.back() == '*') { // RFC 2231
                key.pop_back();
                const size_t q1 = val.find('\'');
                const size_t q2 = q1 == std::string::npos ? q1 : val.find('\'', q1 + 1);
                if (q2 != std::string::npos)
                    val = convertToUtf8(val.substr(0, q1), percentDecode(val.substr(q2 + 1)));
            }
            ct.params[key] = val;
        }
        pos = end < value.size() ? end : std::string::npos;
    }
    return ct;
}

std::string param(const ContentType& ct, const std::string& key)
{
    const auto it = ct.params.find(key);
    return it == ct.params.end() ? std::string() : it->second;
}

std::string decodeTransfer(const std::string& encoding, const std::string& body)
{
    const std::string e = lower(trim(encoding));
    if (e == "base64")
        return base64Decode(body);
    if (e == "quoted-printable")
        return decodeQuotedPrintable(body, false);
    return body;
}

void walk(const Entity& entity, ParsedMessage& out, int depth)
{
    if (depth > 12)
        return;
    const ContentType ct = parseContentType(entity.header("content-type"));
    const ContentType disposition = parseContentType(entity.header("content-disposition"));

    if (ct.type.rfind("multipart/", 0) == 0) {
        const auto it = ct.params.find("boundary");
        if (it == ct.params.end())
            return;
        const std::string delimiter = "--" + it->second;
        const std::string& body = entity.body;
        size_t pos = body.find(delimiter);
        while (pos != std::string::npos) {
            size_t lineEnd = body.find('\n', pos);
            if (lineEnd == std::string::npos)
                break;
            if (body.compare(pos + delimiter.size(), 2, "--") == 0)
                break; // delimitador final
            const size_t start = lineEnd + 1;
            const size_t next = body.find("\n" + delimiter, start);
            size_t partEnd = next == std::string::npos ? body.size() : next;
            if (partEnd > start && body[partEnd - 1] == '\r')
                --partEnd;
            if (partEnd < start)
                partEnd = start;
            walk(splitEntity(std::string_view(body).substr(start, partEnd - start)), out, depth + 1);
            pos = next == std::string::npos ? std::string::npos : next + 1;
        }
        return;
    }

    const bool isAttachment = disposition.type == "attachment"
                              || disposition.params.count("filename")
                              || ct.params.count("name");
    std::string filename = param(disposition, "filename");
    if (filename.empty())
        filename = param(ct, "name");
    filename = decodeHeader(filename);

    const std::string decoded = decodeTransfer(entity.header("content-transfer-encoding"), entity.body);

    if (!isAttachment && (ct.type == "text/plain" || ct.type == "text/html")) {
        const std::string text = convertToUtf8(param(ct, "charset"), decoded);
        std::string& target = ct.type == "text/plain" ? out.text : out.html;
        if (target.empty())
            target = text;
        return;
    }
    Attachment attachment;
    attachment.filename = filename.empty() ? "adjunto" : filename;
    attachment.contentType = ct.type;
    attachment.data = decoded;
    std::string cid = trim(entity.header("content-id"));
    if (cid.size() >= 2 && cid.front() == '<' && cid.back() == '>')
        cid = cid.substr(1, cid.size() - 2);
    attachment.contentId = cid;
    out.attachments.push_back(std::move(attachment));
}

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int64_t daysFromCivil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

bool isAscii(std::string_view text)
{
    return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x80 && (c >= 0x20 || c == '\t'); });
}

} // namespace

// ---------------------------------------------------------------------------

bool isValidUtf8(std::string_view s)
{
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        size_t n;
        uint32_t cp;
        if (c < 0x80) { ++i; continue; }
        else if (c >= 0xC2 && c <= 0xDF) { n = 2; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { n = 3; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { n = 4; cp = c & 0x07; }
        else return false;
        if (i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k) {
            if ((uint8_t(s[i + k]) & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (uint8_t(s[i + k]) & 0x3F);
        }
        if ((n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n;
    }
    return true;
}

std::string sanitizeUtf8(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        if (c < 0x80) {
            // controles (menos tab, salto de linea y retorno) se vuelven espacios; NUL incluido
            out += (c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F ? ' ' : char(c);
            ++i;
            continue;
        }
        size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 ? 2 : 0;
        if (n && i + n <= s.size() && isValidUtf8(s.substr(i, n))) {
            out.append(s.substr(i, n));
            i += n;
        } else {
            out += "\xEF\xBF\xBD"; // U+FFFD, un byte invalido a la vez
            ++i;
        }
    }
    return out;
}

std::string clampUtf8(std::string text, size_t maxBytes)
{
    if (text.size() <= maxBytes)
        return text;
    size_t cut = maxBytes;
    while (cut > 0 && (uint8_t(text[cut]) & 0xC0) == 0x80)
        --cut; // no partir un caracter
    text.resize(cut);
    text += "...";
    return text;
}

std::string Address::formatted() const
{
    return name.empty() ? email : name + " <" + email + ">";
}

std::string base64Encode(std::string_view data, bool wrapLines)
{
    std::string out;
    int line = 0;
    for (size_t i = 0; i < data.size(); i += 3) {
        const uint32_t b0 = uint8_t(data[i]);
        const uint32_t b1 = i + 1 < data.size() ? uint8_t(data[i + 1]) : 0;
        const uint32_t b2 = i + 2 < data.size() ? uint8_t(data[i + 2]) : 0;
        const uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < data.size() ? kB64[(v >> 6) & 63] : '=';
        out += i + 2 < data.size() ? kB64[v & 63] : '=';
        line += 4;
        if (wrapLines && line >= 76 && i + 3 < data.size()) {
            out += "\r\n";
            line = 0;
        }
    }
    return out;
}

std::string base64Decode(std::string_view data)
{
    std::array<int, 256> table;
    table.fill(-1);
    for (int i = 0; i < 64; ++i)
        table[uint8_t(kB64[i])] = i;
    std::string out;
    uint32_t buffer = 0;
    int bits = 0;
    for (const char c : data) {
        const int v = table[uint8_t(c)];
        if (v < 0)
            continue; // ignora espacios, '=' y saltos de linea
        buffer = (buffer << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((buffer >> bits) & 0xFF);
        }
    }
    return out;
}

std::string decodeHeader(std::string_view value)
{
    std::string out;
    size_t pos = 0;
    bool lastWasEncoded = false;
    while (pos < value.size()) {
        const size_t start = value.find("=?", pos);
        if (start == std::string_view::npos) {
            out.append(value.substr(pos));
            break;
        }
        const size_t q1 = value.find('?', start + 2);
        const size_t q2 = q1 == std::string_view::npos ? q1 : value.find('?', q1 + 1);
        const size_t end = q2 == std::string_view::npos ? q2 : value.find("?=", q2 + 1);
        if (end == std::string_view::npos || q2 != q1 + 2) {
            out.append(value.substr(pos, start + 2 - pos));
            pos = start + 2;
            lastWasEncoded = false;
            continue;
        }
        std::string between(value.substr(pos, start - pos));
        if (!(lastWasEncoded && trim(between).empty()))
            out += between;
        std::string charset(value.substr(start + 2, q1 - start - 2));
        const size_t star = charset.find('*');
        if (star != std::string::npos)
            charset.resize(star);
        const char enc = char(std::tolower(value[q1 + 1]));
        const std::string_view payload = value.substr(q2 + 1, end - q2 - 1);
        const std::string raw = enc == 'b' ? base64Decode(payload) : decodeQuotedPrintable(payload, true);
        out += convertToUtf8(charset, raw);
        pos = end + 2;
        lastWasEncoded = true;
    }
    return out;
}

std::string encodeHeader(std::string_view value)
{
    if (isAscii(value))
        return std::string(value);
    std::string out;
    size_t pos = 0;
    while (pos < value.size()) {
        size_t len = std::min<size_t>(45, value.size() - pos);
        while (pos + len < value.size() && (uint8_t(value[pos + len]) & 0xC0) == 0x80)
            --len; // no cortar un caracter UTF-8
        if (!out.empty())
            out += "\r\n ";
        out += "=?UTF-8?B?" + base64Encode(value.substr(pos, len), false) + "?=";
        pos += len;
    }
    return out;
}

std::vector<Address> parseAddressList(std::string_view value)
{
    std::vector<std::string> pieces;
    std::string current;
    bool quoted = false;
    int angle = 0, comment = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        const char c = value[i];
        if (c == '\\' && quoted && i + 1 < value.size()) {
            current += c;
            current += value[++i];
            continue;
        }
        if (c == '"' && comment == 0) quoted = !quoted;
        else if (!quoted && c == '(') ++comment;
        else if (!quoted && c == ')' && comment > 0) --comment;
        else if (!quoted && comment == 0 && c == '<') ++angle;
        else if (!quoted && comment == 0 && c == '>' && angle > 0) --angle;
        if (!quoted && !angle && !comment && (c == ',' || c == ';')) {
            pieces.push_back(current);
            current.clear();
            continue;
        }
        current += c;
    }
    pieces.push_back(current);

    std::vector<Address> out;
    for (const std::string& piece : pieces) {
        const std::string text = trim(piece);
        if (text.empty())
            continue;
        Address address;
        const size_t lt = text.rfind('<');
        const size_t gt = text.rfind('>');
        if (lt != std::string::npos && gt != std::string::npos && gt > lt) {
            address.email = trim(text.substr(lt + 1, gt - lt - 1));
            std::string name = trim(text.substr(0, lt));
            if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
                std::string unq;
                for (size_t i = 1; i + 1 < name.size(); ++i) {
                    if (name[i] == '\\' && i + 2 < name.size())
                        ++i;
                    unq += name[i];
                }
                name = unq;
            }
            address.name = decodeHeader(name);
        } else {
            std::string email = text;
            const size_t paren = email.find('(');
            if (paren != std::string::npos)
                email = trim(email.substr(0, paren));
            address.email = email;
        }
        if (address.email.find('@') != std::string::npos)
            out.push_back(std::move(address));
    }
    return out;
}

int64_t parseDate(std::string_view value)
{
    static const std::map<std::string, int> months = {
        {"jan", 1}, {"feb", 2}, {"mar", 3}, {"apr", 4}, {"may", 5}, {"jun", 6},
        {"jul", 7}, {"aug", 8}, {"sep", 9}, {"oct", 10}, {"nov", 11}, {"dec", 12}};
    std::string text(value);
    const size_t comma = text.find(',');
    if (comma != std::string::npos)
        text = text.substr(comma + 1);
    std::vector<std::string> tokens;
    std::string token;
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!token.empty()) tokens.push_back(token), token.clear();
        } else if (c == '(') {
            break;
        } else {
            token += c;
        }
    }
    if (!token.empty())
        tokens.push_back(token);
    if (tokens.size() < 4)
        return 0;
    try {
        const int day = std::stoi(tokens[0]);
        const auto month = months.find(lower(tokens[1]).substr(0, 3));
        if (month == months.end())
            return 0;
        int year = std::stoi(tokens[2]);
        if (year < 100)
            year += year < 50 ? 2000 : 1900;
        int h = 0, m = 0, s = 0;
        std::sscanf(tokens[3].c_str(), "%d:%d:%d", &h, &m, &s);
        int offset = 0;
        if (tokens.size() > 4) {
            const std::string& z = tokens[4];
            if ((z[0] == '+' || z[0] == '-') && z.size() == 5) {
                const int hh = std::stoi(z.substr(1, 2)), mm = std::stoi(z.substr(3, 2));
                offset = (hh * 60 + mm) * (z[0] == '-' ? -1 : 1);
            }
        }
        const int64_t days = daysFromCivil(year, unsigned(month->second), unsigned(day));
        return days * 86400 + h * 3600 + m * 60 + s - int64_t(offset) * 60;
    } catch (...) {
        return 0;
    }
}

std::string htmlToText(std::string_view html)
{
    std::string out;
    size_t i = 0;
    auto skipElement = [&](const std::string& name) {
        const std::string closing = "</" + name;
        std::string rest = lower(html.substr(i));
        const size_t end = rest.find(closing);
        if (end == std::string::npos) {
            i = html.size();
            return;
        }
        const size_t gt = rest.find('>', end);
        i += gt == std::string::npos ? rest.size() : gt + 1;
    };
    while (i < html.size()) {
        if (html[i] == '<') {
            const size_t gt = html.find('>', i);
            if (gt == std::string_view::npos)
                break;
            std::string tag = lower(html.substr(i + 1, gt - i - 1));
            const size_t nameEnd = tag.find_first_of(" \t\r\n/");
            const std::string name = tag.substr(tag[0] == '/' ? 1 : 0,
                                                nameEnd == std::string::npos ? std::string::npos
                                                                             : (tag[0] == '/' ? nameEnd - 1 : nameEnd));
            i = gt + 1;
            if (tag.rfind("!--", 0) == 0) {
                const size_t endc = html.find("-->", i - 1);
                i = endc == std::string_view::npos ? html.size() : endc + 3;
            } else if (name == "script" || name == "style" || name == "head") {
                if (tag[0] != '/')
                    skipElement(name);
            } else if (name == "br" || name == "p" || name == "div" || name == "tr" || name == "li"
                       || name == "h1" || name == "h2" || name == "h3" || name == "blockquote") {
                if (out.empty() || out.back() != '\n')
                    out += '\n';
                if (name == "li" && tag[0] != '/')
                    out += "- ";
            } else if (name == "td" || name == "th") {
                out += ' ';
            }
        } else if (html[i] == '&') {
            const size_t semi = html.find(';', i);
            if (semi != std::string_view::npos && semi - i <= 8) {
                const std::string ent(html.substr(i + 1, semi - i - 1));
                std::string rep;
                if (ent == "amp") rep = "&";
                else if (ent == "lt") rep = "<";
                else if (ent == "gt") rep = ">";
                else if (ent == "quot") rep = "\"";
                else if (ent == "apos" || ent == "#39") rep = "'";
                else if (ent == "nbsp") rep = " ";
                else if (!ent.empty() && ent[0] == '#') {
                    try {
                        const long cp = ent[1] == 'x' || ent[1] == 'X' ? std::stol(ent.substr(2), nullptr, 16)
                                                                       : std::stol(ent.substr(1));
                        if (cp < 0x80) rep = std::string(1, char(cp));
                        else if (cp < 0x800) rep = {char(0xC0 | (cp >> 6)), char(0x80 | (cp & 0x3F))};
                        else if (cp < 0x10000) rep = {char(0xE0 | (cp >> 12)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
                        else rep = {char(0xF0 | (cp >> 18)), char(0x80 | ((cp >> 12) & 0x3F)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
                    } catch (...) {}
                }
                if (!rep.empty()) {
                    out += rep;
                    i = semi + 1;
                    continue;
                }
            }
            out += html[i++];
        } else {
            const char c = html[i++];
            if (c == '\r' || c == '\n' || c == '\t')
                out += ' ';
            else
                out += c;
        }
    }
    // colapsar espacios y lineas en blanco repetidas
    std::string clean;
    int newlines = 0;
    bool space = false;
    for (const char c : out) {
        if (c == '\n') {
            ++newlines;
            space = false;
            if (newlines <= 2)
                clean += '\n';
        } else if (c == ' ') {
            if (!space && newlines == 0 && !clean.empty())
                clean += ' ';
            space = true;
        } else {
            newlines = 0;
            space = false;
            clean += c;
        }
    }
    return trim(clean);
}

// Sustituye cid:XXXX por data: URI en el HTML (imagenes pequenas) y las quita
// de la lista de adjuntos, porque ya se ven dentro del mensaje.
static void embedInlineImages(ParsedMessage& m)
{
    if (m.html.empty())
        return;
    constexpr size_t kMaxInline = 4 * 1024 * 1024;
    std::vector<Attachment> kept;
    for (Attachment& a : m.attachments) {
        bool used = false;
        if (!a.contentId.empty() && a.contentType.rfind("image/", 0) == 0 && a.data.size() <= kMaxInline) {
            const std::string needle = "cid:" + a.contentId;
            const std::string lowerHtml = lower(m.html);
            const std::string lowerNeedle = lower(needle);
            std::string out;
            size_t pos = 0;
            for (size_t hit; (hit = lowerHtml.find(lowerNeedle, pos)) != std::string::npos;) {
                out.append(m.html, pos, hit - pos);
                out += "data:" + a.contentType + ";base64," + base64Encode(a.data, false);
                pos = hit + needle.size();
                used = true;
            }
            if (used) {
                out.append(m.html, pos, std::string::npos);
                m.html = std::move(out);
            }
        }
        if (!used)
            kept.push_back(std::move(a));
    }
    m.attachments = std::move(kept);
}

std::string previewFromText(std::string_view text, size_t maxBytes)
{
    // saltos de linea y espacios repetidos -> uno solo; las lineas citadas (">") no aportan nada a la vista previa
    std::string out;
    bool space = true;
    size_t pos = 0;
    while (pos < text.size() && out.size() < maxBytes + 16) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos)
            eol = text.size();
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol + 1;
        size_t first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t' || line[first] == '\r'))
            ++first;
        if (first < line.size() && line[first] == '>')
            continue;
        for (const char c : line.substr(first)) {
            if (c == ' ' || c == '\t' || c == '\r') {
                if (!space)
                    out += ' ';
                space = true;
            } else {
                out += c;
                space = false;
            }
        }
        if (!space) {
            out += ' ';
            space = true;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return clampUtf8(sanitizeUtf8(out), maxBytes);
}

std::string makePreview(std::string_view partialRawMessage)
{
    const ParsedMessage m = parseMessage(partialRawMessage);
    if (!m.text.empty()) {
        // Algunos remitentes envian HTML como text/plain (sin cabecera text/html): si el
        // cuerpo parece un documento HTML, se limpia para no mostrar etiquetas en la vista previa.
        const std::string head = lower(std::string(m.text.substr(0, 1024)));
        if (head.find("<html") != std::string::npos || head.find("<meta") != std::string::npos
            || head.find("<body") != std::string::npos || head.find("<div") != std::string::npos
            || head.find("<table") != std::string::npos || head.find("<!doctype") != std::string::npos)
            return previewFromText(htmlToText(m.text));
        return previewFromText(m.text);
    }
    return previewFromText(htmlToText(m.html));
}

ParsedMessage parseHeaders(std::string_view rawHeaders)
{
    const Entity entity = splitEntity(std::string(rawHeaders) + "\r\n\r\n");
    ParsedMessage m;
    m.from = parseAddressList(entity.header("from"));
    m.to = parseAddressList(entity.header("to"));
    m.cc = parseAddressList(entity.header("cc"));
    m.replyTo = parseAddressList(entity.header("reply-to"));
    m.subject = clampUtf8(sanitizeUtf8(decodeHeader(entity.header("subject"))), 500);
    m.date = parseDate(entity.header("date"));
    m.messageId = clampUtf8(sanitizeUtf8(entity.header("message-id")), 300);
    m.inReplyTo = clampUtf8(sanitizeUtf8(entity.header("in-reply-to")), 300);
    m.references = clampUtf8(sanitizeUtf8(entity.header("references")), 4000);
    for (auto* list : {&m.from, &m.to, &m.cc, &m.replyTo}) {
        if (list->size() > 100)
            list->resize(100);
        for (Address& a : *list) {
            a.name = clampUtf8(sanitizeUtf8(a.name), 200);
            a.email = clampUtf8(sanitizeUtf8(a.email), 320);
        }
    }
    // fechas imposibles (anio 99999, negativas...) no deben llegar a la interfaz
    if (m.date < 0 || m.date > 4102444800LL) // 2100-01-01
        m.date = 0;
    return m;
}

ParsedMessage parseMessage(std::string_view raw)
{
    const Entity entity = splitEntity(raw);
    // parseHeaders se detiene en la primera linea en blanco, asi que acepta el mensaje entero
    ParsedMessage m = parseHeaders(raw);
    walk(entity, m, 0);
    if (m.text.empty() && !m.html.empty())
        m.text = htmlToText(m.html);
    embedInlineImages(m);
    m.text = sanitizeUtf8(m.text);
    m.html = sanitizeUtf8(m.html);
    for (Attachment& a : m.attachments)
        a.filename = clampUtf8(sanitizeUtf8(a.filename), 255);
    return m;
}

std::string generateMessageId(const std::string& domain)
{
    std::random_device rd;
    std::mt19937_64 gen(rd());
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%llx.%llx",
                  (unsigned long long)std::chrono::system_clock::now().time_since_epoch().count(),
                  (unsigned long long)gen());
    return "<" + std::string(buffer) + "@" + (domain.empty() ? "localhost" : domain) + ">";
}

namespace {

std::string formatAddress(const Address& a)
{
    if (a.name.empty())
        return a.email;
    std::string name = a.name;
    if (!isAscii(name))
        name = encodeHeader(name);
    else if (name.find_first_of("()<>[]:;@\\,.\"") != std::string::npos) {
        std::string q = "\"";
        for (const char c : name) {
            if (c == '"' || c == '\\') q += '\\';
            q += c;
        }
        name = q + "\"";
    }
    return name + " <" + a.email + ">";
}

std::string addressHeader(const std::string& name, const std::vector<Address>& list)
{
    std::string out = name + ": ";
    size_t lineLen = out.size();
    for (size_t i = 0; i < list.size(); ++i) {
        const std::string piece = formatAddress(list[i]) + (i + 1 < list.size() ? "," : "");
        if (i > 0 && lineLen + piece.size() > 76) {
            out += "\r\n ";
            lineLen = 1;
        } else if (i > 0) {
            out += ' ';
            ++lineLen;
        }
        out += piece;
        lineLen += piece.size();
    }
    return out + "\r\n";
}

std::string normalizeCrlf(std::string_view text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r'))
            out += '\r';
        out += text[i];
    }
    return out;
}

std::string sanitizeFilename(const std::string& name)
{
    std::string out;
    for (const char c : name)
        out += (c == '"' || c == '\\' || c == '/' || c == '\r' || c == '\n') ? '_' : c;
    return out;
}

} // namespace

std::string buildMessage(const OutgoingMessage& m, const std::string& messageId)
{
    std::string out;
    out += addressHeader("From", {m.from});
    if (!m.to.empty()) out += addressHeader("To", m.to);
    if (!m.cc.empty()) out += addressHeader("Cc", m.cc);
    out += "Subject: " + encodeHeader(m.subject) + "\r\n";

    char date[64];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&now, &tm);
    std::strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &tm);
    out += std::string("Date: ") + date + "\r\n";
    out += "Message-ID: " + messageId + "\r\n";
    if (!m.inReplyTo.empty()) out += "In-Reply-To: " + m.inReplyTo + "\r\n";
    if (!m.references.empty()) out += "References: " + m.references + "\r\n";
    out += "MIME-Version: 1.0\r\nUser-Agent: Cutefish Mail\r\n";

    const std::string textPart = "Content-Type: text/plain; charset=utf-8\r\n"
                                 "Content-Transfer-Encoding: base64\r\n\r\n"
                                 + base64Encode(normalizeCrlf(m.body), true) + "\r\n";
    if (m.attachments.empty())
        return out + textPart;

    const std::string boundary = "=_cutefish_" + generateMessageId("b").substr(1, 20);
    out += "Content-Type: multipart/mixed; boundary=\"" + boundary + "\"\r\n\r\n";
    out += "--" + boundary + "\r\n" + textPart;
    for (const Attachment& a : m.attachments) {
        const std::string name = sanitizeFilename(a.filename);
        const std::string type = a.contentType.empty() ? "application/octet-stream" : a.contentType;
        out += "--" + boundary + "\r\n";
        out += "Content-Type: " + type + "; name=\"" + encodeHeader(name) + "\"\r\n";
        out += "Content-Transfer-Encoding: base64\r\n";
        out += "Content-Disposition: attachment; filename=\"" + encodeHeader(name) + "\"\r\n\r\n";
        out += base64Encode(a.data, true) + "\r\n";
    }
    out += "--" + boundary + "--\r\n";
    return out;
}

} // namespace mailcore
