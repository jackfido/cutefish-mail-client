#include "html.h"

#include <string_view>
#include <algorithm>
#include <cctype>
#include <set>
#include <vector>

namespace mailcore {

namespace {

std::string lower(std::string_view s)
{
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

std::string trim(std::string_view s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

struct Attribute
{
    std::string name; // minusculas
    std::string value;
    bool hasValue = false;
};

struct Tag
{
    bool closing = false;
    std::string name;
    std::vector<Attribute> attributes;
    size_t end = 0; // posicion tras '>'
};

// Lee la etiqueta que empieza en html[pos] == '<'. false si no es una etiqueta valida.
bool parseTag(const std::string& html, size_t pos, Tag& tag)
{
    size_t i = pos + 1;
    tag = {};
    if (i < html.size() && html[i] == '/') {
        tag.closing = true;
        ++i;
    }
    const size_t nameStart = i;
    while (i < html.size() && (std::isalnum(static_cast<unsigned char>(html[i])) || html[i] == '-' || html[i] == ':'))
        ++i;
    if (i == nameStart)
        return false;
    tag.name = lower(html.substr(nameStart, i - nameStart));

    while (i < html.size()) {
        while (i < html.size() && (std::isspace(static_cast<unsigned char>(html[i])) || html[i] == '/'))
            ++i;
        if (i >= html.size())
            return false;
        if (html[i] == '>') {
            tag.end = i + 1;
            return true;
        }
        const size_t attrStart = i;
        while (i < html.size() && !std::isspace(static_cast<unsigned char>(html[i])) && html[i] != '=' && html[i] != '>'
               && html[i] != '/')
            ++i;
        Attribute attr;
        attr.name = lower(html.substr(attrStart, i - attrStart));
        while (i < html.size() && std::isspace(static_cast<unsigned char>(html[i])))
            ++i;
        if (i < html.size() && html[i] == '=') {
            attr.hasValue = true;
            ++i;
            while (i < html.size() && std::isspace(static_cast<unsigned char>(html[i])))
                ++i;
            if (i < html.size() && (html[i] == '"' || html[i] == '\'')) {
                const char quote = html[i++];
                const size_t valueStart = i;
                while (i < html.size() && html[i] != quote)
                    ++i;
                attr.value = html.substr(valueStart, i - valueStart);
                if (i < html.size())
                    ++i;
            } else {
                const size_t valueStart = i;
                while (i < html.size() && !std::isspace(static_cast<unsigned char>(html[i])) && html[i] != '>')
                    ++i;
                attr.value = html.substr(valueStart, i - valueStart);
            }
        }
        if (!attr.name.empty())
            tag.attributes.push_back(std::move(attr));
    }
    return false;
}

bool isRemoteUrl(const std::string& value)
{
    const std::string v = lower(trim(value));
    return v.rfind("http:", 0) == 0 || v.rfind("https:", 0) == 0 || v.rfind("//", 0) == 0 || v.rfind("ftp:", 0) == 0;
}

std::string escapeAttribute(const std::string& value)
{
    std::string out;
    for (const char c : value) {
        if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

// Quita los url(...) que no sean data: y los @import. Marca si habia remotos.
std::string stripRemoteCss(const std::string& css, bool& hadRemote)
{
    std::string out;
    size_t i = 0;
    while (i < css.size()) {
        const std::string rest = lower(std::string_view(css).substr(i, 8));
        if (rest.rfind("url(", 0) == 0) {
            const size_t close = css.find(')', i);
            if (close == std::string::npos) {
                out += css.substr(i);
                break;
            }
            std::string arg = trim(css.substr(i + 4, close - i - 4));
            if (!arg.empty() && (arg.front() == '"' || arg.front() == '\''))
                arg = arg.substr(1, arg.size() >= 2 ? arg.size() - 2 : 0);
            if (lower(arg).rfind("data:image/", 0) == 0) {
                out += css.substr(i, close - i + 1);
            } else {
                if (isRemoteUrl(arg))
                    hadRemote = true;
                out += "url()";
            }
            i = close + 1;
        } else if (rest.rfind("@import", 0) == 0) {
            const size_t semi = css.find(';', i);
            hadRemote = true;
            i = semi == std::string::npos ? css.size() : semi + 1;
        } else if (rest.rfind("expression", 0) == 0) {
            i += 10; // IE antiguo; inofensivo aqui, se elimina por si acaso
        } else {
            out += css[i++];
        }
    }
    return out;
}

bool safeHref(const std::string& value)
{
    const std::string v = lower(trim(value));
    return v.rfind("http:", 0) == 0 || v.rfind("https:", 0) == 0 || v.rfind("mailto:", 0) == 0
           || v.rfind("tel:", 0) == 0 || v.rfind("#", 0) == 0;
}

const std::set<std::string>& droppedElements() // se elimina la etiqueta y su contenido
{
    static const std::set<std::string> s = {"script", "iframe", "frame", "frameset", "object", "embed", "applet",
                                            "noscript", "template", "audio", "video", "source", "track", "canvas",
                                            "svg", "math", "title"};
    return s;
}

const std::set<std::string>& strippedTags() // se elimina solo la etiqueta
{
    static const std::set<std::string> s = {"html", "head", "body", "meta", "link", "base", "form", "input", "button",
                                            "select", "textarea", "option", "label", "fieldset", "legend", "dialog"};
    return s;
}

} // namespace

HtmlDocument prepareHtml(const std::string& raw, bool allowRemote)
{
    HtmlDocument result;
    std::string body;
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] != '<') {
            const size_t next = raw.find('<', i);
            body.append(raw, i, next == std::string::npos ? std::string::npos : next - i);
            i = next == std::string::npos ? raw.size() : next;
            continue;
        }
        if (raw.compare(i, 4, "<!--") == 0) { // comentarios (incluye condicionales de Outlook)
            const size_t end = raw.find("-->", i + 4);
            i = end == std::string::npos ? raw.size() : end + 3;
            continue;
        }
        if (raw.compare(i, 2, "<!") == 0 || raw.compare(i, 2, "<?") == 0) { // doctype, XML
            const size_t end = raw.find('>', i);
            i = end == std::string::npos ? raw.size() : end + 1;
            continue;
        }
        Tag tag;
        if (!parseTag(raw, i, tag)) { // '<' suelto: se escapa
            body += "&lt;";
            ++i;
            continue;
        }
        i = tag.end;

        if (droppedElements().count(tag.name)) {
            if (!tag.closing) {
                // saltar hasta el cierre correspondiente
                const std::string closing = "</" + tag.name;
                size_t search = i;
                for (;;) {
                    const size_t pos = lower(std::string_view(raw).substr(search, std::string::npos)).find(closing);
                    if (pos == std::string::npos) {
                        i = raw.size();
                        break;
                    }
                    const size_t gt = raw.find('>', search + pos);
                    i = gt == std::string::npos ? raw.size() : gt + 1;
                    break;
                }
            }
            continue;
        }
        if (strippedTags().count(tag.name))
            continue;

        if (tag.name == "style") {
            if (tag.closing) {
                body += "</style>";
                continue;
            }
            const size_t close = lower(std::string_view(raw).substr(i)).find("</style");
            const std::string css = raw.substr(i, close == std::string::npos ? std::string::npos : close);
            bool remote = false;
            const std::string safe = stripRemoteCss(css, remote);
            result.hasRemoteContent |= remote;
            body += "<style>" + safe + "</style>";
            if (close == std::string::npos) {
                i = raw.size();
            } else {
                const size_t gt = raw.find('>', i + close);
                i = gt == std::string::npos ? raw.size() : gt + 1;
            }
            continue;
        }

        if (tag.closing) {
            body += "</" + tag.name + ">";
            continue;
        }

        std::string out = "<" + tag.name;
        for (const Attribute& a : tag.attributes) {
            if (a.name.rfind("on", 0) == 0 || a.name == "srcdoc" || a.name == "formaction" || a.name == "target"
                || a.name == "ping" || a.name == "http-equiv")
                continue;
            if (a.name == "href") {
                if (tag.name == "a" && safeHref(a.value))
                    out += " href=\"" + escapeAttribute(a.value) + "\"";
                continue;
            }
            if (a.name == "src" || a.name == "background" || a.name == "poster" || a.name == "lowsrc"
                || a.name == "srcset" || a.name == "data" || a.name == "xlink:href") {
                const std::string v = lower(trim(a.value));
                if (v.rfind("data:image/", 0) == 0) {
                    out += " " + a.name + "=\"" + escapeAttribute(a.value) + "\"";
                } else if (isRemoteUrl(v) || a.name == "srcset") {
                    result.hasRemoteContent = true;
                    if (allowRemote && a.name != "srcset")
                        out += " " + a.name + "=\"" + escapeAttribute(a.value) + "\"";
                }
                continue; // cid: sin resolver, javascript:, etc. se descartan
            }
            if (a.name == "style") {
                bool remote = false;
                const std::string css = stripRemoteCss(a.value, remote);
                result.hasRemoteContent |= remote;
                out += " style=\"" + escapeAttribute(allowRemote ? a.value : css) + "\"";
                continue;
            }
            out += " " + a.name;
            if (a.hasValue)
                out += "=\"" + escapeAttribute(a.value) + "\"";
        }
        out += ">";
        body += out;
    }

    const std::string csp = std::string("default-src 'none'; img-src data:") + (allowRemote ? " https: http:" : "")
                            + "; style-src 'unsafe-inline'; font-src data:; script-src 'none'; connect-src 'none'; "
                              "media-src 'none'; object-src 'none'; frame-src 'none'; base-uri 'none'; "
                              "form-action 'none'";
    result.html =
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta http-equiv=\"Content-Security-Policy\" content=\"" + csp + "\">"
        "<meta name=\"color-scheme\" content=\"light\">"
        "<style>html{background:#fff}body{font-family:sans-serif;font-size:15px;line-height:1.45;color:#1a1a1a;"
        "background:#fff;margin:16px;overflow-wrap:anywhere}img{max-width:100%;height:auto}"
        "table{max-width:100%}pre{white-space:pre-wrap}a{color:#0a58ca}"
        "blockquote{border-left:3px solid #ccc;margin:.5em 0;padding-left:.8em;color:#555}</style>"
        "</head><body>" + body + "</body></html>";
    return result;
}

} // namespace mailcore
