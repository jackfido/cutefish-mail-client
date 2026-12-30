// Controlador: une la capa core (IMAP/SMTP/SQLite) con la interfaz.
// Toda su API se usa desde el hilo de la UI.
#pragma once

#include <utility>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/event_loop.h"
#include "core/service.h"

namespace mail {

using mailcore::MessageRow;

namespace base = ::cutefish::base;

struct ComposeDraft
{
    std::string accountId;
    std::string to, cc, bcc, subject, body;
    std::string inReplyTo, references;
    std::vector<mailcore::Attachment> attachments;
    std::vector<MessageRow> selectedMessages() const;

};

// Que muestra la lista de mensajes: una carpeta concreta de una cuenta, o una vista entre cuentas.
enum class MailboxView { Folder, AllInboxes, Flagged, AllDrafts, AllSent };

// Una fila de la barra lateral (encabezado de seccion o elemento seleccionable).
struct SidebarEntry
{
    enum class Kind { Header, Item };
    Kind kind = Kind::Item;
    std::string title;
    std::string icon;
    int badge = 0; // no leidos
    MailboxView view = MailboxView::Folder;
    std::string account, folder; // solo para view == Folder
    bool selected = false;
};

std::string folderDisplayName(const mailcore::FolderRow& folder); // traducido segun su funcion
const char* folderIconName(const mailcore::FolderRow& folder);

class AppController
{
public:
    explicit AppController(base::EventLoop& loop);
    ~AppController();

    bool init(std::string& error);

    // --- estado -----------------------------------------------------------
    std::vector<mailcore::Account> accounts() const { return m_accountStore->accounts(); }
    std::optional<mailcore::Account> account(const std::string& id) const { return m_accountStore->find(id); }
    // Cuenta activa: la de la ultima carpeta elegida (para redactar y para "ajustes de la cuenta").
    const std::string& currentAccount() const { return m_accountId; }
    const std::string& currentFolder() const { return m_folder; }
    MailboxView view() const { return m_view; }
    const std::string& searchText() const { return m_search; }
    std::vector<mailcore::FolderRow> folders() const;

    // --- lo que dibuja la interfaz ----------------------------------------------------
    std::vector<SidebarEntry> sidebarEntries() const;
    std::string selectionTitle() const;    // "All Inboxes", "Inbox"...
    std::string selectionSubtitle() const; // "52 messages, 13 unread"
    std::string accountLabel(const std::string& accountId) const;
    std::string folderLabel(const mailcore::MessageRow& message) const; // carpeta del mensaje, traducida
    bool showsRecipients() const; // Enviados/Borradores: se muestra el destinatario en lugar del remitente
    bool showsOrigin() const { return m_view != MailboxView::Folder; } // vistas entre cuentas: "Inbox - cuenta"
    const std::vector<mailcore::MessageRow>& messages() const { return m_messages; }
    std::optional<mailcore::MessageRow> selected() const;
    bool selectedBody(mailcore::StoredBody& body) const;
    bool isBusy() const { return m_pending > 0; }
    bool inTrash() const;

    // --- navegacion ---------------------------------------------------------
    // Por valor: el callback que llama puede destruirse durante la llamada (ver sidebar.h).
    void selectView(MailboxView view);
    void selectFolder(std::string account, std::string path);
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

    // --- seleccion multiple -------------------------------------------------
    // Ctrl: anade o quita; Shift: rango desde el ancla (la ultima pulsada sin modificador).
    void selectMessage(int64_t id, bool toggle, bool extend);
    bool isMessageSelected(int64_t id) const;
    const std::vector<int64_t>& selectedIds() const { return m_selectedIds; }
    std::vector<MessageRow> selectedMessages() const;
    void clearSelection();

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
    void refreshAccount(std::string account);
    void syncRoleEverywhere(mailcore::FolderRole role);
    std::string pathForRole(const std::string& account, mailcore::FolderRole role) const;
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
    MailboxView m_view = MailboxView::Folder;
    // cache para las filas de la lista: "cuenta\ncarpeta" -> nombre y funcion
    std::map<std::string, std::pair<std::string, mailcore::FolderRole>> m_folderInfo;
    std::string m_search;
    std::vector<mailcore::MessageRow> m_messages;
    int64_t m_selectedId = 0;
    std::vector<int64_t> m_selectedIds;
    int64_t m_anchorId = 0;   // ancla para Shift+clic
    int m_pending = 0;
    int m_timer = -1;
};

std::string formatDate(int64_t epoch, bool full);

} // namespace mail
