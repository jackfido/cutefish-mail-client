// Controlador: une la capa core (IMAP/SMTP/SQLite) con la interfaz.
// Toda su API se usa desde el hilo de la UI.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/event_loop.h"
#include "core/service.h"

namespace mail {

namespace base = ::cutefish::base;

struct ComposeDraft
{
    std::string accountId;
    std::string to, cc, bcc, subject, body;
    std::string inReplyTo, references;
    std::vector<mailcore::Attachment> attachments;
};

class AppController
{
public:
    explicit AppController(base::EventLoop& loop);
    ~AppController();

    bool init(std::string& error);

    // --- estado -----------------------------------------------------------
    std::vector<mailcore::Account> accounts() const { return m_accountStore->accounts(); }
    std::optional<mailcore::Account> account(const std::string& id) const { return m_accountStore->find(id); }
    const std::string& currentAccount() const { return m_accountId; }
    const std::string& currentFolder() const { return m_folder; }
    std::vector<mailcore::FolderRow> folders() const;
    const std::vector<mailcore::MessageRow>& messages() const { return m_messages; }
    std::optional<mailcore::MessageRow> selected() const;
    bool selectedBody(mailcore::StoredBody& body) const;
    bool isBusy() const { return m_pending > 0; }
    bool inTrash() const;

    // --- navegacion ---------------------------------------------------------
    void selectAccount(std::string id); // por valor: el callback que llama puede destruirse durante la llamada
    void selectFolder(std::string path);
    void setSearch(std::string text);
    void refresh();
    void openMessage(int64_t id);
    void closeMessage();

    // --- acciones sobre el mensaje elegido ----------------------------------------
    void toggleRead();
    void toggleFlagged();
    void deleteSelected();
    void saveAttachment(int index, std::string path);
    std::optional<ComposeDraft> replyDraft(bool replyAll) const;
    std::optional<ComposeDraft> forwardDraft() const;
    ComposeDraft newDraft() const;

    // --- cuentas ---------------------------------------------------------------
    // allowFileSecret: el usuario acepto guardar la contrasena en un archivo si no hay llavero.
    // Si el llavero falla y no hay permiso, `error` empieza por "KEYRING:".
    std::string addAccount(mailcore::Account account, const std::string& password, bool allowFileSecret,
                           std::string& error);
    bool updateAccount(const mailcore::Account& account, const std::string& password, bool allowFileSecret,
                       std::string& error);
    bool removeAccount(const std::string& id, std::string& error);
    void testAccount(const mailcore::Account& account, const std::string& password,
                     mailcore::MailService::Done done);

    // --- envio -------------------------------------------------------------------
    void send(const std::string& accountId, mailcore::OutgoingMessage message, mailcore::MailService::Done done);

    // --- notificaciones hacia la UI ---------------------------------------------------
    std::function<void()> onFoldersChanged;
    std::function<void()> onMessagesChanged;
    std::function<void()> onSelectionChanged; // cambio de mensaje o llego su cuerpo
    std::function<void()> onAccountsChanged;
    std::function<void(const std::string& message, bool isError)> onStatus;
    std::function<void(bool busy)> onBusyChanged;

private:
    void reload();
    void begin();
    void end();
    mailcore::MailService::Done tracked(mailcore::MailService::Done after);
    void report(bool ok, const std::string& message);
    void startTimer();

    base::EventLoop& m_loop;
    mailcore::Database m_db;
    std::unique_ptr<mailcore::AccountStore> m_accountStore;
    std::unique_ptr<mailcore::FallbackSecretStore> m_secrets;
    std::unique_ptr<mailcore::MailService> m_service;

    std::string m_accountId;
    std::string m_folder;
    std::string m_search;
    std::vector<mailcore::MessageRow> m_messages;
    int64_t m_selectedId = 0;
    int m_pending = 0;
    int m_timer = -1;
};

std::string formatDate(int64_t epoch, bool full);

} // namespace mail
