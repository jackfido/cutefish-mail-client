// Ventana principal y coordinacion de dialogos, menus y ventanas de redaccion.
#pragma once

#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <algorithm>
#include <spawn.h>

#include <memory>
#include <optional>
#include <vector>

#include "account_dialog.h"
#include "icon_button.h"
#include "core/relaunch.h"
#include "settings_dialog.h"
#include "tr.h"
#include "actions.h"
#include "app_controller.h"
#include "compose_window.h"
#include "message_list.h"
#include "reader.h"
#include "sidebar.h"
#include "ui/application.h"
#include "ui/button.h"
#include "ui/dialog_window.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/menu.h"
#include "ui/sidebar_divider.h"
#include "ui/toast.h"
#include "ui/window.h"
#include "ui/window_header.h"

#include "ui/icon_image.h"

namespace mail {

using namespace cutefish::ui;

// Ventana completa. La ventana es translucida y el compositor desenfoca lo que hay detras; solo la barra lateral
// deja ver ese desenfoque, porque la lista y el lector se pintan opacos (igual que las apps nativas de macOS).
class MailView : public Row
{
public:
    static constexpr double kSidebarMin = 190;
    static constexpr double kSidebarMax = 320;
    static constexpr double kSidebarDefault = 232;

    MailView(AppController& controller, Actions& actions)
    {
        m_sidebarPane = addChild<SidebarPane>();
        m_sidebarPane->setLayoutHints({.fillHeight = true, .preferredWidth = kSidebarDefault});
        // la barra de 52 px de la columna izquierda lleva los botones de ventana del toolkit
        auto* header = m_sidebarPane->addChild<WindowHeader>(kBandHeight);
        header->setLayoutHints({.fillWidth = true});
        m_sidebar = m_sidebarPane->addChild<Sidebar>(controller);
        m_sidebar->setLayoutHints({.fillWidth = true, .fillHeight = true});

        auto* divider = addChild<SidebarDivider>(kSidebarMin, kSidebarMax, kSidebarDefault);
        divider->setLayoutHints({.fillHeight = true, .preferredWidth = SidebarDivider::kWidth});
        divider->onResized = [this](double width) {
            m_sidebarPane->setLayoutHints({.fillHeight = true, .preferredWidth = width});
        };

        m_list = addChild<MessageListPanel>(controller, actions);
        m_list->setLayoutHints({.fillHeight = true, .preferredWidth = 340});

        m_reader = addChild<Reader>(controller, actions);
        m_reader->setLayoutHints({.fillWidth = true, .fillHeight = true});
    }

    Sidebar* sidebar() const { return m_sidebar; }
    MessageListPanel* list() const { return m_list; }
    Reader* reader() const { return m_reader; }

protected:
    void layout() override
    {
        Row::layout();
        applyBlur();
    }

private:
    // El compositor desenfoca el cuerpo completo de la ventana (con esquinas redondeadas, salvo maximizada o en mosaico).
    void applyBlur()
    {
        Window* w = window();
        if (!w || !w->backgroundGlassAvailable())
            return;
        const WindowStates& st = w->states();
        const double radius = st.maximized || st.fullScreen || st.tiled ? 0 : Theme::current().windowRadius;
        w->setBackgroundBlur(localRect(), radius);
    }

    SidebarPane* m_sidebarPane;
    Sidebar* m_sidebar;
    MessageListPanel* m_list;
    Reader* m_reader;
};

class MailApp
{
public:
    MailApp(Application& application, AppController& controller)
        : m_app(application)
        , m_controller(controller)
        , m_toast(&m_window)
    {
        buildActions();

        m_window.setTitle(tr("Mail"));
        m_window.setMinimumSize({1120, 600}); // la barra del lector necesita ~505 px
        m_window.resize({1240, 780});
        auto view = std::make_unique<MailView>(m_controller, m_actions);
        m_view = view.get();
        m_window.setContentView(std::move(view));
        if (m_window.backgroundGlassAvailable()) // ventana translucida sobre el desenfoque del compositor
            m_window.setBackgroundColor(ColorId::TranslucentWindowBackground);

        m_view->reader()->onOpenLink = [this](const std::string& url) { openLink(url); };

        buildMenu();
        buildShortcuts();
        wireController();
        refreshAll();
    }

    // Argumentos con los que se reinicia la aplicacion (los de la linea de comandos, sin argv[0] ni --lang).
    void setLaunchArguments(std::vector<std::string> arguments) { m_launchArguments = std::move(arguments); }

    void show()
    {
        m_window.show();
        if (m_controller.accounts().empty())
            openAccountDialog(std::nullopt);
        else
            m_controller.refresh();
    }

private:
    void buildActions()
    {
        m_actions.newMessage = [this] { openCompose(m_controller.newDraft()); };
        m_actions.refresh = [this] { m_controller.refresh(); };
        m_actions.reply = [this] { if (auto d = m_controller.replyDraft(false)) openCompose(*d); };
        m_actions.replyAll = [this] { if (auto d = m_controller.replyDraft(true)) openCompose(*d); };
        m_actions.forward = [this] { if (auto d = m_controller.forwardDraft()) openCompose(*d); };
        m_actions.toggleRead = [this] { m_controller.toggleRead(); };
        m_actions.toggleFlagged = [this] { m_controller.toggleFlagged(); };
        m_actions.remove = [this] { removeSelected(); };
        m_actions.addAccount = [this] { openAccountDialog(std::nullopt); };
        m_actions.editAccount = [this] {
            if (auto a = m_controller.account(m_controller.currentAccount()))
                openAccountDialog(*a);
        };
        m_actions.openSettings = [this] {
            m_settingsDialog.reset();
            m_settingsDialog = std::make_unique<SettingsDialog>(&m_window, [this] {
                // se muestra fuera del callback del dialogo que se acaba de cerrar
                m_app.loop().post([this] { promptRestart(); });
            });
            m_settingsDialog->show();
        };
        m_actions.about = [this] { openAboutDialog(); };
        m_actions.quit = [this] { m_app.quit(); };
    }

    template<typename F>
    static std::function<void()> guarded(F& action)
    {
        return [&action] { if (action) action(); };
    }

    void buildMenu()
    {
        m_menu = std::make_unique<Menu>();

        Menu* app = m_menu->addSubmenu(tr("Mail"));
        app->setRole(MenuRole::Application);
        app->addItem(tr("Add Account…"), guarded(m_actions.addAccount));
        m_editAccountItem = app->addItem(tr("Current Account Settings…"), guarded(m_actions.editAccount));
        app->addSeparator();
        app->addItem(tr("Settings…"), guarded(m_actions.openSettings), "Ctrl+,");
        app->addItem(tr("About…"), guarded(m_actions.about)); // nuevo
        app->addSeparator();
        app->addItem(tr("Quit"), guarded(m_actions.quit), "Ctrl+Q");
        m_appMenu = app;

        Menu* mailbox = m_menu->addSubmenu(tr("Mailbox"));
        mailbox->addItem(tr("New Message"), guarded(m_actions.newMessage), "Ctrl+N");
        mailbox->addItem(tr("Refresh"), guarded(m_actions.refresh), "F5");

        Menu* message = m_menu->addSubmenu(tr("Message"));
        m_messageMenu = message;
        m_replyItem = message->addItem(tr("Reply"), guarded(m_actions.reply), "Ctrl+R");
        m_replyAllItem = message->addItem(tr("Reply All"), guarded(m_actions.replyAll), "Ctrl+Shift+R");
        m_forwardItem = message->addItem(tr("Forward"), guarded(m_actions.forward), "Ctrl+Shift+F");
        message->addSeparator();
        m_readItem = message->addItem(tr("Mark as Read / Unread"), guarded(m_actions.toggleRead), "Ctrl+Shift+U");
        m_flagItem = message->addItem(tr("Flag / Unflag"), guarded(m_actions.toggleFlagged), "Ctrl+Shift+L");
        message->addSeparator();
        m_deleteItem = message->addItem(tr("Delete"), guarded(m_actions.remove), tr("Del"));

        m_app.setMainMenu(m_menu.get());
    }

    void buildShortcuts()
    {
        const uint32_t ctrl = ControlModifier;
        const uint32_t ctrlShift = ControlModifier | ShiftModifier;
        constexpr uint32_t kF5 = 0xffc2;
        m_window.addShortcut(ctrl, key::letter('n'), guarded(m_actions.newMessage));
        m_window.addShortcut(0, kF5, guarded(m_actions.refresh));
        m_window.addShortcut(ctrl, key::letter('r'), guarded(m_actions.reply));
        m_window.addShortcut(ctrlShift, key::letter('r'), guarded(m_actions.replyAll));
        m_window.addShortcut(ctrlShift, key::letter('f'), guarded(m_actions.forward));
        m_window.addShortcut(ctrlShift, key::letter('u'), guarded(m_actions.toggleRead));
        m_window.addShortcut(ctrlShift, key::letter('l'), guarded(m_actions.toggleFlagged));
        m_window.addShortcut(0, key::Delete, guarded(m_actions.remove));
        m_window.addShortcut(ctrl, key::letter('q'), guarded(m_actions.quit));
        m_window.addShortcut(ctrl, uint32_t(','), guarded(m_actions.openSettings)); // keysym de la coma
    }

    void wireController()
    {
        m_controller.onFoldersChanged = [this] { m_view->sidebar()->update(); };
        m_controller.onMessagesChanged = [this] { m_view->list()->update(); };
        m_controller.onSelectionChanged = [this] {
            m_view->list()->refreshSelection();
            m_view->reader()->update();
            updateMenus();
        };
        m_controller.onAccountsChanged = [this] { refreshAll(); };
        m_controller.onBusyChanged = [this](bool busy) { m_view->list()->setBusy(busy); };
        m_controller.onStatus = [this](const std::string& message, bool isError) {
            if (!message.empty())
                m_toast.show(isError ? tr("Error: %1", {message}) : message,
                             isError ? Toast::Long : Toast::Normal);
        };
    }

    void refreshAll()
    {
        m_view->sidebar()->update();
        m_view->list()->update();
        m_view->reader()->update();
        updateMenus();
    }

    void updateMenus()
    {
        const bool has = m_controller.selected().has_value();
        for (size_t item : {m_replyItem, m_replyAllItem, m_forwardItem, m_readItem, m_flagItem, m_deleteItem})
            m_messageMenu->setItemEnabled(item, has);
        m_appMenu->setItemEnabled(m_editAccountItem, !m_controller.currentAccount().empty());
    }

    void openAboutDialog()
    {
        // 1) Destruimos la ventana anterior (si existe) y creamos una nueva.
        //    Esto soluciona el bug de "no se puede volver a abrir después de cerrar".
        m_aboutDialog.reset();
        m_aboutDialog = std::make_unique<DialogWindow>(&m_window, tr("About Mail"));

        // 2) Contenido: Column con márgenes y separación.
        auto* col = m_aboutDialog->setContent<Column>();
        col->setMargins({28, 44, 28, 24});   // 44 arriba: espacio para la "x" de cerrar
        col->setSpacing(6);

        // --- 3) Ícono de la aplicación ---
        // auto* icon = col->addChild<cutefish::ui::IconImage>("cutefish-mail", 64);
        // Si el nombre del ícono no coincide, puedes usar la ruta absoluta:
        // auto* icon = col->addChild<cutefish::ui::IconImage>("/usr/share/icons/hicolor/128x128/apps/cutefish-mail.png", 64);

        // --- 4) Título grande: "Mail" / "Correo" en negrita y centrado ---
        // auto* title = col->addChild<Label>(tr("Mail"));
        // title->setFontSize(24);
        // title->setWeight(700);                // negrita (700 = Bold)
        // title->setTextAlignment(Label::TextAlignment::Center);  // ← FIX: usa Label::TextAlignment::Center

        // --- 5) Subtítulo ---
        // col->addChild<Label>(tr("Read and send your email."));

        /* --- 6) Datos (versión, autor, licencia, componentes, fecha) ---
        col->addChild<Label>(tr("Version %1", {"0.11"}));
        col->addChild<Label>(tr("Author: %1", {"Alf Delgado"}));
        col->addChild<Label>(tr("Email: %1", {"alfdelgadomtz@gmail.com"}));
        col->addChild<Label>(tr("License: %1", {"GPL-3.0"}));
        col->addChild<Label>(tr("Components: OpenSSL, SQLite3, CutefishToolkit"));
        col->addChild<Label>(tr("Build date: %1", {__DATE__}));*/

        // --- 7) Enlace al repositorio ---
        //auto* link = col->addChild<cutefish::ui::Label>(https://github.com/jackfido/cutefish-mail-client");
        // auto* link = col->addChild<cutefish::ui::Label>();
        // Si quieres que sea clicable, descomenta la línea de abajo:
        // link->onClicked = [this] { openLink("https://github.com/jackfido/cutefish-mail-client"); };
        // Label::Span span;
        // span.text = "https://github.com/jackfido/cutefish-mail-client";
        // span.underline = true;
        // span.link = "https://github.com/jackfido/cutefish-mail-client";
        // link->setTextAlignment(Label::TextAlignment::Center);
        // link->setSpans({span});

        auto* iconRow = col->addChild<Row>();
        LayoutHints rowHints;
        rowHints.fillWidth = true;
        iconRow->setLayoutHints(rowHints);

        iconRow->addStretch();
        iconRow->addChild<IconImage>("cutefish-mail", 64);
        iconRow->addStretch();

        auto* titleRow = col->addChild<Row>();
        titleRow->setLayoutHints(rowHints);

        titleRow->addStretch();
        auto* title = titleRow->addChild<Label>(tr("Mail"));
        title->setFontSize(24);
        title->setWeight(700);
        titleRow->addStretch();

        auto* subtitleRow = col->addChild<Row>();
        subtitleRow->setLayoutHints(rowHints);

        subtitleRow->addStretch();
        subtitleRow->addChild<Label>(tr("Read and send your email."));
        subtitleRow->addStretch();

        auto* linkRow = col->addChild<Row>();
        linkRow->setLayoutHints(rowHints);

        linkRow->addStretch();

        auto* linkLabel = linkRow->addChild<Label>();

        Label::Span span;
        span.text = "https://github.com/jackfido/cutefish-mail-client";
        span.underline = true;
        span.link = "https://github.com/jackfido/cutefish-mail-client";

        linkLabel->setSpans({span});

        linkRow->addStretch();
        
        // 8) Mostramos el diálogo
        m_aboutDialog->show();
    }

    static std::string percentDecode(const std::string& in)
    {
        std::string out;
        for (size_t i = 0; i < in.size(); ++i) {
            if (in[i] == '%' && i + 2 < in.size() + 0 && std::isxdigit(static_cast<unsigned char>(in[i + 1]))
                && std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
                out += char(std::stoi(in.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else if (in[i] == '+') {
                out += ' ';
            } else {
                out += in[i];
            }
        }
        return out;
    }

    // Enlaces de un mensaje: mailto abre la redaccion; http(s) se abre en el navegador
    // del sistema. Nada mas se ejecuta jamas.
    void openLink(const std::string& url)
    {
        std::string lower = url.substr(0, 8);
        for (char& c : lower)
            c = char(std::tolower(static_cast<unsigned char>(c)));

        if (lower.rfind("mailto:", 0) == 0) {
            ComposeDraft draft = m_controller.newDraft();
            const std::string rest = url.substr(7);
            const size_t q = rest.find('?');
            draft.to = percentDecode(rest.substr(0, q));
            if (q != std::string::npos) {
                std::string query = rest.substr(q + 1);
                size_t pos = 0;
                while (pos < query.size()) {
                    size_t amp = query.find('&', pos);
                    const std::string pair = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
                    const size_t eq = pair.find('=');
                    if (eq != std::string::npos) {
                        std::string key = pair.substr(0, eq);
                        for (char& c : key)
                            c = char(std::tolower(static_cast<unsigned char>(c)));
                        const std::string value = percentDecode(pair.substr(eq + 1));
                        if (key == "subject") draft.subject = value;
                        else if (key == "cc") draft.cc = value;
                        else if (key == "bcc") draft.bcc = value;
                        else if (key == "body") draft.body = value + draft.body;
                    }
                    if (amp == std::string::npos)
                        break;
                    pos = amp + 1;
                }
            }
            openCompose(std::move(draft));
            return;
        }
        if (lower.rfind("http://", 0) != 0 && lower.rfind("https://", 0) != 0)
            return;
        // sin shell: el enlace viaja como argumento, nunca se interpreta
        pid_t pid = 0;
        const char* argv[] = {"xdg-open", url.c_str(), nullptr};
        if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0)
            m_toast.show(tr("Could not open the link in the browser"), Toast::Long);
    }

    void openCompose(ComposeDraft draft)
    {
        if (m_controller.accounts().empty()) {
            openAccountDialog(std::nullopt);
            return;
        }
        auto compose = std::make_unique<ComposeWindow>(m_controller, std::move(draft),
                                                       [this](ComposeWindow* done) { discardCompose(done); });
        compose->show();
        m_composers.push_back(std::move(compose));
    }

    void discardCompose(ComposeWindow* done)
    {
        // se llama desde callbacks de la propia ventana: liberar en la siguiente vuelta del loop
        m_app.loop().post([this, done] {
            m_composers.erase(std::remove_if(m_composers.begin(), m_composers.end(),
                                             [done](const auto& c) { return c.get() == done; }),
                              m_composers.end());
        });
    }

    void openAccountDialog(std::optional<mailcore::Account> existing)
    {
        m_accountDialog.reset();
        m_accountDialog = std::make_unique<AccountDialog>(&m_window, m_controller, std::move(existing));
        m_accountDialog->show();
    }

    void promptRestart()
    {
        m_confirm = std::make_unique<ConfirmDialog>(&m_window, tr("Restart Mail?"),
                                                    tr("The language was changed. Mail needs to restart to apply it."));
        m_confirm->setConfirmText(tr("Restart Now"));
        m_confirm->setCancelText(tr("Later"));
        m_confirm->onAccepted = [this] {
            std::string error;
            if (mailcore::relaunchCurrentProcess(m_launchArguments, error))
                m_app.loop().post([this] { m_app.quit(); }); // tras salir del callback del dialogo
            else
                m_toast.show(tr("Error: %1", {error}), Toast::Long);
        };
        m_confirm->show();
    }

    void removeSelected()
    {
        if (!m_controller.selected())
            return;
        if (!m_controller.inTrash()) {
            m_controller.deleteSelected();
            return;
        }
        m_confirm = std::make_unique<ConfirmDialog>(&m_window, tr("Delete permanently?"),
                                                    tr("This message will be deleted from the server and cannot be recovered."));
        m_confirm->setConfirmText(tr("Delete"));
        m_confirm->setDestructive(true);
        m_confirm->onAccepted = [this] { m_controller.deleteSelected(); };
        m_confirm->show();
    }

    Application& m_app;
    AppController& m_controller;
    Actions m_actions;
    Window m_window;
    Toast m_toast;
    MailView* m_view = nullptr;
    std::unique_ptr<Menu> m_menu;
    Menu* m_appMenu = nullptr;
    Menu* m_messageMenu = nullptr;
    size_t m_editAccountItem = 0, m_replyItem = 0, m_replyAllItem = 0, m_forwardItem = 0, m_readItem = 0,
           m_flagItem = 0, m_deleteItem = 0;
    std::vector<std::unique_ptr<ComposeWindow>> m_composers;
    std::unique_ptr<AccountDialog> m_accountDialog;
    std::unique_ptr<SettingsDialog> m_settingsDialog;
    std::unique_ptr<DialogWindow> m_aboutDialog;
    std::vector<std::string> m_launchArguments;
    std::unique_ptr<ConfirmDialog> m_confirm;
};

} // namespace mail
