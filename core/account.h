// Cuentas de correo: configuracion en disco y contrasenas en el llavero.
#pragma once

#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "net.h"

namespace mailcore {

struct Account
{
    std::string id; // identificador estable (se genera al crear)
    std::string displayName;
    std::string email;
    std::string username;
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

// Implementacion libsecret; devuelve nullptr si no esta disponible.
SecretStore* createKeyringSecretStore();

} // namespace mailcore
