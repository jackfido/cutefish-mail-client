#include "account.h"

#include <libsecret/secret.h>

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

namespace mailcore {

namespace {

std::string defaultPath()
{
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::string base;
    if (xdg && *xdg)
        base = xdg;
    else if (const char* home = std::getenv("HOME"))
        base = std::string(home) + "/.config";
    else
        base = ".";
    return base + "/cutefish/mail/accounts.conf";
}

void makeDirs(const std::string& file)
{
    for (size_t pos = file.find('/', 1); pos != std::string::npos; pos = file.find('/', pos + 1))
        mkdir(file.substr(0, pos).c_str(), 0700);
}

const char* securityName(Security s)
{
    return s == Security::Tls ? "tls" : s == Security::StartTls ? "starttls" : "none";
}

Security securityFrom(const std::string& s, Security fallback)
{
    if (s == "tls") return Security::Tls;
    if (s == "starttls") return Security::StartTls;
    if (s == "none") return Security::None;
    return fallback;
}

std::string escapeValue(const std::string& v)
{
    std::string out;
    for (const char c : v) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') continue;
        else out += c;
    }
    return out;
}

std::string unescapeValue(const std::string& v)
{
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            ++i;
            out += v[i] == 'n' ? '\n' : v[i];
        } else {
            out += v[i];
        }
    }
    return out;
}

const SecretSchema* schema()
{
    static const SecretSchema s = {"org.cutefish.Mail", SECRET_SCHEMA_NONE,
                                   {{"account", SECRET_SCHEMA_ATTRIBUTE_STRING},
                                    {"NULL", SECRET_SCHEMA_ATTRIBUTE_STRING}}};
    return &s;
}

class KeyringSecretStore : public SecretStore
{
public:
    bool store(const std::string& id, const std::string& password, std::string& error) override
    {
        GError* gerror = nullptr;
        const gboolean ok = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT,
                                                       "Cutefish Mail", password.c_str(), nullptr,
                                                       &gerror, "account", id.c_str(), nullptr);
        if (!ok) {
            error = gerror ? gerror->message : "No se pudo guardar en el llavero";
            if (gerror)
                g_error_free(gerror);
        }
        return ok;
    }

    std::optional<std::string> lookup(const std::string& id) override
    {
        GError* gerror = nullptr;
        gchar* value = secret_password_lookup_sync(schema(), nullptr, &gerror, "account", id.c_str(), nullptr);
        if (gerror)
            g_error_free(gerror);
        if (!value)
            return std::nullopt;
        std::string out = value;
        secret_password_free(value);
        return out;
    }

    void remove(const std::string& id) override
    {
        GError* gerror = nullptr;
        secret_password_clear_sync(schema(), nullptr, &gerror, "account", id.c_str(), nullptr);
        if (gerror)
            g_error_free(gerror);
    }
};

} // namespace

SecretStore* createKeyringSecretStore() { return new KeyringSecretStore(); }

std::optional<Account> accountPreset(const std::string& email)
{
    const size_t at = email.find('@');
    if (at == std::string::npos)
        return std::nullopt;
    std::string domain = email.substr(at + 1);
    std::transform(domain.begin(), domain.end(), domain.begin(), [](unsigned char c) { return char(std::tolower(c)); });

    Account a;
    a.email = email;
    a.username = email;
    if (domain == "gmail.com" || domain == "googlemail.com") {
        a.imapHost = "imap.gmail.com";
        a.smtpHost = "smtp.gmail.com";
    } else if (domain == "outlook.com" || domain == "hotmail.com" || domain == "live.com") {
        a.imapHost = "outlook.office365.com";
        a.smtpHost = "smtp-mail.outlook.com";
    } else if (domain == "icloud.com" || domain == "me.com") {
        a.imapHost = "imap.mail.me.com";
        a.smtpHost = "smtp.mail.me.com";
    } else if (domain == "yahoo.com") {
        a.imapHost = "imap.mail.yahoo.com";
        a.smtpHost = "smtp.mail.yahoo.com";
    } else {
        a.imapHost = "imap." + domain;
        a.smtpHost = "smtp." + domain;
    }
    return a;
}

AccountStore::AccountStore(std::string path)
    : m_path(path.empty() ? defaultPath() : std::move(path))
{
}

bool AccountStore::load(std::string& error)
{
    std::lock_guard lock(m_mutex);
    m_accounts.clear();
    std::ifstream in(m_path);
    if (!in)
        return true; // aun no hay cuentas
    std::map<std::string, std::map<std::string, std::string>> sections;
    std::vector<std::string> order;
    std::string line, section;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        if (line[0] == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            order.push_back(section);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty())
            continue;
        sections[section][line.substr(0, eq)] = unescapeValue(line.substr(eq + 1));
    }
    for (const std::string& id : order) {
        auto& kv = sections[id];
        Account a;
        a.id = id;
        a.displayName = kv["name"];
        a.email = kv["email"];
        a.username = kv["username"];
        a.imapHost = kv["imap.host"];
        a.imapPort = uint16_t(std::atoi(kv["imap.port"].c_str()));
        a.imapSecurity = securityFrom(kv["imap.security"], Security::Tls);
        a.smtpHost = kv["smtp.host"];
        a.smtpPort = uint16_t(std::atoi(kv["smtp.port"].c_str()));
        a.smtpSecurity = securityFrom(kv["smtp.security"], Security::StartTls);
        a.acceptInvalidCertificate = kv["acceptInvalidCertificate"] == "true";
        a.allowPlaintextLogin = kv["allowPlaintextLogin"] == "true";
        a.signature = kv["signature"];
        if (!kv["syncWindow"].empty())
            a.syncWindow = std::max(20, std::atoi(kv["syncWindow"].c_str()));
        if (a.imapPort == 0) a.imapPort = 993;
        if (a.smtpPort == 0) a.smtpPort = 587;
        m_accounts.push_back(std::move(a));
    }
    (void)error;
    return true;
}

bool AccountStore::save(std::string& error) const
{
    std::lock_guard lock(m_mutex);
    makeDirs(m_path);
    const std::string tmp = m_path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) {
            error = "No se pudo escribir " + tmp;
            return false;
        }
        for (const Account& a : m_accounts) {
            out << '[' << a.id << "]\n";
            out << "name=" << escapeValue(a.displayName) << '\n';
            out << "email=" << escapeValue(a.email) << '\n';
            out << "username=" << escapeValue(a.username) << '\n';
            out << "imap.host=" << a.imapHost << '\n';
            out << "imap.port=" << a.imapPort << '\n';
            out << "imap.security=" << securityName(a.imapSecurity) << '\n';
            out << "smtp.host=" << a.smtpHost << '\n';
            out << "smtp.port=" << a.smtpPort << '\n';
            out << "smtp.security=" << securityName(a.smtpSecurity) << '\n';
            out << "acceptInvalidCertificate=" << (a.acceptInvalidCertificate ? "true" : "false") << '\n';
            out << "allowPlaintextLogin=" << (a.allowPlaintextLogin ? "true" : "false") << '\n';
            out << "signature=" << escapeValue(a.signature) << '\n';
            out << "syncWindow=" << a.syncWindow << "\n\n";
        }
        if (!out) {
            error = "Error al escribir la configuracion";
            return false;
        }
    }
    chmod(tmp.c_str(), 0600);
    if (std::rename(tmp.c_str(), m_path.c_str()) != 0) {
        error = "No se pudo reemplazar " + m_path;
        return false;
    }
    return true;
}

std::vector<Account> AccountStore::accounts() const
{
    std::lock_guard lock(m_mutex);
    return m_accounts;
}

std::optional<Account> AccountStore::find(const std::string& id) const
{
    std::lock_guard lock(m_mutex);
    for (const Account& a : m_accounts)
        if (a.id == id)
            return a;
    return std::nullopt;
}

std::string AccountStore::add(Account account)
{
    std::lock_guard lock(m_mutex);
    std::random_device rd;
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "acct-%08x", rd());
    account.id = buffer;
    m_accounts.push_back(std::move(account));
    return m_accounts.back().id;
}

bool AccountStore::update(const Account& account)
{
    std::lock_guard lock(m_mutex);
    for (Account& a : m_accounts) {
        if (a.id == account.id) {
            a = account;
            return true;
        }
    }
    return false;
}

bool AccountStore::remove(const std::string& id)
{
    std::lock_guard lock(m_mutex);
    const auto it = std::remove_if(m_accounts.begin(), m_accounts.end(),
                                   [&](const Account& a) { return a.id == id; });
    const bool removed = it != m_accounts.end();
    m_accounts.erase(it, m_accounts.end());
    return removed;
}

} // namespace mailcore
