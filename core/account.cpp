#include "account.h"

#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <utility>
#include <libsecret/secret.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <random>
#include <sstream>
#include <thread>

#include "i18n.h"
#include "log.h"
#include "mime.h"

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

// libsecret puede bloquearse ~25 s si no hay servicio D-Bus: se ejecuta en un
// hilo aparte y se abandona pasado el tiempo limite.
template<typename T>
bool runWithTimeout(std::function<T()> work, int seconds, T& result)
{
    auto promise = std::make_shared<std::promise<T>>();
    std::future<T> future = promise->get_future();
    std::thread([work = std::move(work), promise] { promise->set_value(work()); }).detach();
    if (future.wait_for(std::chrono::seconds(seconds)) != std::future_status::ready)
        return false;
    result = future.get();
    return true;
}

class KeyringSecretStore : public SecretStore
{
public:
    bool store(const std::string& id, const std::string& password, std::string& error) override
    {
        struct Result { bool ok; std::string error; } result{false, {}};
        const bool finished = runWithTimeout<Result>(
            [id, password] {
                GError* gerror = nullptr;
                const gboolean ok = secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, "Cutefish Mail",
                                                               password.c_str(), nullptr, &gerror, "account",
                                                               id.c_str(), nullptr);
                Result r{ok != 0, {}};
                if (!ok) {
                    r.error = gerror ? gerror->message : tr("could not be saved");
                    if (gerror)
                        g_error_free(gerror);
                }
                return r;
            },
            8, result);
        if (!finished) {
            error = tr("the keyring service is not responding");
            logLine("secret", error);
            return false;
        }
        if (!result.ok) {
            error = result.error;
            logLine("secret", "llavero: " + error);
        }
        return result.ok;
    }

    std::optional<std::string> lookup(const std::string& id) override
    {
        struct Result { bool found; std::string value; } result{false, {}};
        if (!runWithTimeout<Result>(
                [id] {
                    GError* gerror = nullptr;
                    gchar* value = secret_password_lookup_sync(schema(), nullptr, &gerror, "account", id.c_str(), nullptr);
                    if (gerror)
                        g_error_free(gerror);
                    Result r{false, {}};
                    if (value) {
                        r = {true, value};
                        secret_password_free(value);
                    }
                    return r;
                },
                8, result))
            return std::nullopt;
        return result.found ? std::optional<std::string>(result.value) : std::nullopt;
    }

    void remove(const std::string& id) override
    {
        bool done = false;
        runWithTimeout<bool>(
            [id] {
                GError* gerror = nullptr;
                secret_password_clear_sync(schema(), nullptr, &gerror, "account", id.c_str(), nullptr);
                if (gerror)
                    g_error_free(gerror);
                return true;
            },
            8, done);
    }
};

class FileSecretStore : public SecretStore
{
public:
    explicit FileSecretStore(std::string path)
        : m_path(path.empty() ? defaultSecretsPath() : std::move(path))
    {
    }

    bool store(const std::string& id, const std::string& password, std::string& error) override
    {
        std::lock_guard lock(m_mutex);
        std::map<std::string, std::string> all = read();
        all[id] = base64Encode(password, false);
        return write(all, error);
    }

    std::optional<std::string> lookup(const std::string& id) override
    {
        std::lock_guard lock(m_mutex);
        const auto all = read();
        const auto it = all.find(id);
        if (it == all.end())
            return std::nullopt;
        return base64Decode(it->second);
    }

    void remove(const std::string& id) override
    {
        std::lock_guard lock(m_mutex);
        std::map<std::string, std::string> all = read();
        if (all.erase(id)) {
            std::string ignored;
            write(all, ignored);
        }
    }

private:
    static std::string defaultSecretsPath()
    {
        std::string path = defaultPath();
        return path.substr(0, path.find_last_of('/')) + "/secrets.conf";
    }

    std::map<std::string, std::string> read() const
    {
        std::map<std::string, std::string> all;
        std::ifstream in(m_path);
        std::string line;
        while (std::getline(in, line)) {
            const size_t eq = line.find('=');
            if (eq != std::string::npos)
                all[line.substr(0, eq)] = line.substr(eq + 1);
        }
        return all;
    }

    bool write(const std::map<std::string, std::string>& all, std::string& error) const
    {
        makeDirs(m_path);
        const std::string tmp = m_path + ".tmp";
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600); // nace 0600, sin ventana de lectura
        if (fd < 0) {
            error = tr("Could not write %1", {tmp});
            return false;
        }
        std::string data;
        for (const auto& [key, value] : all)
            data += key + "=" + value + "\n";
        const bool ok = ::write(fd, data.data(), data.size()) == ssize_t(data.size());
        ::close(fd);
        if (!ok || std::rename(tmp.c_str(), m_path.c_str()) != 0) {
            error = tr("Could not save the password file");
            return false;
        }
        return true;
    }

    std::string m_path;
    std::mutex m_mutex;
};

} // namespace

SecretStore* createKeyringSecretStore() { return new KeyringSecretStore(); }
SecretStore* createFileSecretStore(std::string path) { return new FileSecretStore(std::move(path)); }

FallbackSecretStore::FallbackSecretStore(SecretStore* keyring, SecretStore* file)
    : m_keyring(keyring)
    , m_file(file)
{
}

FallbackSecretStore::~FallbackSecretStore()
{
    delete m_keyring;
    delete m_file;
}

bool FallbackSecretStore::storeWithConsent(const std::string& id, const std::string& password, bool allowFile,
                                           std::string& error)
{
    std::string keyringError;
    if (m_keyring->store(id, password, keyringError)) {
        m_file->remove(id); // por si antes estaba en el archivo
        return true;
    }
    if (!allowFile) {
        error = "KEYRING:" + tr("Could not save the password in the system keyring (%1). Install and start a keyring "
                                "service (gnome-keyring or kwallet), or allow saving it in a local file.",
                                {keyringError});
        return false;
    }
    logLine("secret", "saving password to a local file because no keyring is available");
    return m_file->store(id, password, error);
}

std::optional<std::string> FallbackSecretStore::lookup(const std::string& id)
{
    if (auto value = m_file->lookup(id)) // el archivo es local y rapido: primero
        return value;
    return m_keyring->lookup(id);
}

void FallbackSecretStore::remove(const std::string& id)
{
    m_file->remove(id);
    m_keyring->remove(id);
}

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

namespace {
bool isGoogleHost(std::string host)
{
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return host.find("gmail.com") != std::string::npos || host.find("googlemail.com") != std::string::npos;
}
} // namespace

bool serverKeepsSentCopy(const Account& account) { return isGoogleHost(account.smtpHost); }

std::string normalizePassword(const Account& account, const std::string& password)
{
    if (!isGoogleHost(account.imapHost) && !isGoogleHost(account.smtpHost))
        return password;
    std::string out;
    for (const char c : password)
        if (!std::isspace(static_cast<unsigned char>(c)))
            out += c;
    return out;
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
        a.protocol = kv["protocol"] == "pop3" ? Protocol::Pop3 : Protocol::Imap;
        a.leaveOnServer = kv["leaveOnServer"] != "false";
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
        if (a.imapPort == 0) a.imapPort = a.protocol == Protocol::Pop3 ? 995 : 993;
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
            error = tr("Could not write %1", {tmp});
            return false;
        }
        for (const Account& a : m_accounts) {
            out << '[' << a.id << "]\n";
            out << "name=" << escapeValue(a.displayName) << '\n';
            out << "email=" << escapeValue(a.email) << '\n';
            out << "username=" << escapeValue(a.username) << '\n';
            out << "protocol=" << (a.protocol == Protocol::Pop3 ? "pop3" : "imap") << '\n';
            out << "leaveOnServer=" << (a.leaveOnServer ? "true" : "false") << '\n';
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
            error = tr("Error writing the configuration");
            return false;
        }
    }
    chmod(tmp.c_str(), 0600);
    if (std::rename(tmp.c_str(), m_path.c_str()) != 0) {
        error = tr("Could not replace %1", {m_path});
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
