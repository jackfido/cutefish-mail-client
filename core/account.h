// Cuentas de correo: configuracion en disco y contrasenas en el llavero.
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "net.h"

namespace mailcore {

enum class Protocol { Imap, Pop3 };

struct Account
{
    std::string id; // identificador estable (se genera al crear)
    std::string displayName;
    std::string email;
    std::string username;
    // Servidor de ENTRADA. Los campos conservan el prefijo "imap" por compatibilidad con
    // configuraciones guardadas; con protocol == Pop3 son el host/puerto/seguridad POP3.
    Protocol protocol = Protocol::Imap;
    bool leaveOnServer = true; // solo POP3: no borrar del servidor lo descargado
    std::string imapHost;
    uint16_t imapPort = 993;
    Security imapSecurity = Security::Tls;
    std::string smtpHost;
    uint16_t smtpPort = 587;
    Security smtpSecurity = Security::StartTls;
    bool acceptInvalidCertificate = false;
    bool allowPlaintextLogin = false;
    std::string signature;
    int syncWindow = 200; // mensajes recientes por carpeta
};

// Rellena servidores conocidos a partir del dominio del correo.
std::optional<Account> accountPreset(const std::string& email);

// Gmail guarda por si mismo una copia en "Enviados" de todo lo que sale por su SMTP: si el cliente
// ademas la subiera por IMAP, cada mensaje enviado quedaria duplicado.
bool serverKeepsSentCopy(const Account& account);

// Las contrasenas de aplicacion de Google se muestran en 4 grupos separados por espacios: se
// guardan sin ellos. Las demas contrasenas no se tocan (pueden contener espacios).
std::string normalizePassword(const Account& account, const std::string& password);

class AccountStore
{
public:
    // path vacio => ~/.config/cutefish/mail/accounts.conf
    explicit AccountStore(std::string path = {});

    bool load(std::string& error);
    bool save(std::string& error) const;

    // Seguro entre hilos: devuelve copias.
    std::vector<Account> accounts() const;
    std::optional<Account> find(const std::string& id) const;
    std::string add(Account account); // devuelve el id asignado
    bool update(const Account& account);
    bool remove(const std::string& id);

private:
    std::string m_path;
    std::vector<Account> m_accounts;
    mutable std::mutex m_mutex;
};

// Contrasenas en el llavero (libsecret). Nunca se guardan en disco.
class SecretStore
{
public:
    virtual ~SecretStore() = default;
    virtual bool store(const std::string& accountId, const std::string& password, std::string& error) = 0;
    virtual std::optional<std::string> lookup(const std::string& accountId) = 0;
    virtual void remove(const std::string& accountId) = 0;
};

// Implementacion libsecret (con tiempo limite si el servicio no responde).
SecretStore* createKeyringSecretStore();

// Respaldo para escritorios sin servicio de llavero: archivo 0600 en
// ~/.config/cutefish/mail/secrets.conf. NO esta cifrado (solo lo protegen los
// permisos del usuario), por eso solo se usa con consentimiento explicito.
SecretStore* createFileSecretStore(std::string path = {});

// Llavero primero; el archivo solo si el usuario lo permitio y el llavero fallo.
class FallbackSecretStore : public SecretStore
{
public:
    FallbackSecretStore(SecretStore* keyring, SecretStore* file);
    ~FallbackSecretStore() override;

    // Si el llavero falla, devuelve false con error que empieza por "KEYRING:".
    bool storeWithConsent(const std::string& accountId, const std::string& password, bool allowFile,
                          std::string& error);

    bool store(const std::string& accountId, const std::string& password, std::string& error) override
    {
        return storeWithConsent(accountId, password, false, error);
    }
    std::optional<std::string> lookup(const std::string& accountId) override;
    void remove(const std::string& accountId) override;

private:
    SecretStore* m_keyring;
    SecretStore* m_file;
};

} // namespace mailcore
