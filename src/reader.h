// Columna derecha estilo Mail de macOS: barra de herramientas (iconos con tooltip + busqueda), encabezado con
// avatar, remitente, asunto, destinatarios y fecha, y el cuerpo (HTML con WebKit o texto) con sus adjuntos.
#pragma once

#include <cstdint>
#include <utility>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "actions.h"
#include "app_controller.h"
#include "base/paths.h"
#include "core/html.h"
#include "icon_button.h"
#include "panes.h"
#include "tr.h"
#include "ui/file_chooser.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/search_field.h"
#include "ui/text_area.h"
#include "ui/theme.h"

#ifdef CUTEFISH_MAIL_WEBKIT
#include "html_view.h"
#endif

namespace mail {

using namespace cutefish::ui;

inline std::string humanSize(size_t bytes)
{
    char buffer[32];
    if (bytes < 1024)
        std::snprintf(buffer, sizeof(buffer), "%zu B", bytes);
    else if (bytes < 1024 * 1024)
        std::snprintf(buffer, sizeof(buffer), "%.0f KB", double(bytes) / 1024);
    else
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", double(bytes) / (1024 * 1024));
    return buffer;
}

class Reader : public Pane
{
public:
    static constexpr int kMaxAttachmentButtons = 6;

    // Un clic en un enlace del mensaje HTML (solo http, https y mailto llegan hasta aqui).
    std::function<void(const std::string& url)> onOpenLink;

    Reader(AppController& controller, Actions& actions)
        : m_controller(controller)
        , m_actions(actions)
    {
        // ---- barra de herramientas (como la de Mail: iconos con tooltip, busqueda a la derecha) ----
        m_toolbar = addChild<Band>();
        m_read = tool("mail-envelope", tr("Mark as Unread"), [this] { call(m_actions.toggleRead); });
        tool("mail-compose", tr("New Message"), [this] { call(m_actions.newMessage); }, false);
        gap();
        m_reply = tool("mail-reply", tr("Reply"), [this] { call(m_actions.reply); });
        m_replyAll = tool("mail-reply-all", tr("Reply All"), [this] { call(m_actions.replyAll); });
        m_forward = tool("mail-forward", tr("Forward"), [this] { call(m_actions.forward); });
        gap();
        m_flag = tool("mail-flag", tr("Flag"), [this] { call(m_actions.toggleFlagged); });
        m_delete = tool("mail-trash", tr("Delete"), [this] { call(m_actions.remove); });
        m_toolbar->addStretch();
        m_search = m_toolbar->addChild<SearchField>(tr("Search"));
        m_search->setLayoutHints({.preferredWidth = 190});
        m_search->onTextChanged = [this] {
            if (!m_syncingSearch)
                m_controller.setSearch(m_search->text());
        };

        // ---- sin mensaje elegido ----
        m_placeholder = addChild<Label>();
        m_placeholder->setFontSize(18);
        m_placeholder->setWeight(600);
        m_placeholder->setColor(Theme::current().disabledText);
        m_placeholder->setTextAlignment(Label::TextAlignment::Center);
        m_placeholder->setVerticallyCentered(true);
        m_placeholder->setLayoutHints({.fillWidth = true, .fillHeight = true});

        // ---- mensaje elegido ----
        m_content = addChild<Column>();
        m_content->setLayoutHints({.fillWidth = true, .fillHeight = true});

        auto* header = m_content->addChild<Row>();
        header->setMargins({20, 14, 20, 12});
        header->setSpacing(12);
        header->setLayoutHints({.fillWidth = true});
        m_avatar = header->addChild<AvatarView>(40);
        auto* titles = header->addChild<Column>();
        titles->setLayoutHints({.fillWidth = true});
        titles->setSpacing(1);
        m_from = titles->addChild<Label>();
        m_from->setFontSize(14);
        m_from->setWeight(700);
        m_subject = titles->addChild<Label>();
        m_subject->setFontSize(13);
        m_subject->setWrap(true);
        m_subject->setLayoutHints({.fillWidth = true});
        m_to = titles->addChild<Label>();
        m_to->setFontSize(12);
        m_to->setColor(Theme::current().disabledText);
        m_to->setLayoutHints({.fillWidth = true});
        m_date = header->addChild<Label>();
        m_date->setFontSize(12);
        m_date->setColor(Theme::current().disabledText);
        m_date->setTextAlignment(Label::TextAlignment::Right);
        m_date->setLayoutHints({.alignment = Alignment::Start});
        m_content->addChild<HairLine>();

        m_viewBar = m_content->addChild<Row>();
        m_viewBar->setMargins({20, 8, 20, 0});
        m_viewBar->setSpacing(8);
        m_viewBar->setLayoutHints({.fillWidth = true});
        m_remoteLabel = m_viewBar->addChild<Label>(tr("Remote images were blocked to protect your privacy."));
        m_remoteLabel->setFontSize(12);
        m_remoteLabel->setColor(Theme::current().disabledText);
        m_remoteLabel->setVerticallyCentered(true);
        m_loadRemote = m_viewBar->addChild<IconButton>("mail-image", tr("Load Images"));
        m_loadRemote->onClicked = [this] {
            if (const auto row = m_controller.selected())
                m_remoteAllowedFor = row->id;
            update();
        };
        m_viewBar->addStretch();
        m_toggle = m_viewBar->addChild<IconButton>("mail-text", tr("View as Text"));
        m_toggle->onClicked = [this] {
            m_forceText = !m_forceText;
            update();
        };
        m_viewBar->setVisible(false);

        m_attachments = m_content->addChild<Row>();
        m_attachments->setMargins({20, 8, 20, 0});
        m_attachments->setSpacing(8);
        m_attachments->setLayoutHints({.fillWidth = true});
        for (int i = 0; i < kMaxAttachmentButtons; ++i) {
            auto* button = m_attachments->addChild<IconButton>("mail-download");
            button->onClicked = [this, i] { chooseSaveLocation(i); };
            button->setVisible(false);
            m_attachmentButtons.push_back(button);
        }

#ifdef CUTEFISH_MAIL_WEBKIT
        m_html = m_content->addChild<HtmlView>();
        m_html->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_html->onLinkActivated = [this](const std::string& url) {
            if (onOpenLink)
                onOpenLink(url);
        };
        m_html->setVisible(false);
        m_htmlOk = m_html->isAvailable();
#endif

        m_body = m_content->addChild<TextArea>();
        m_body->setReadOnly(true);
        m_body->setFrameVisible(false);
        m_body->setPadding({20, 10, 20, 10});
        m_body->setWrapMode(TextArea::WrapMode::WordWrap);
        m_body->setLayoutHints({.fillWidth = true, .fillHeight = true});

        update();
    }

    void update()
    {
        // el campo de busqueda refleja el estado del controlador (p. ej. se vacia al cambiar de carpeta)
        if (m_search->text() != m_controller.searchText()) {
            m_syncingSearch = true;
            m_search->setText(m_controller.searchText());
            m_syncingSearch = false;
        }

        const std::optional<mailcore::MessageRow> row = m_controller.selected();
        const bool has = row.has_value();
        for (IconButton* b : {m_read, m_reply, m_replyAll, m_forward, m_flag, m_delete})
            b->setEnabled(has);
        m_content->setVisible(has);
        m_placeholder->setVisible(!has);

        if (!has) {
            m_placeholder->setText(m_controller.accounts().empty() ? tr("Add an account to get started")
                                                                     : tr("No Message Selected"));
            m_body->setText({});
            showHtml(false);
            hideAttachments();
            return;
        }

        const std::string senderName = row->fromName.empty() ? row->fromEmail : row->fromName;
        m_avatar->setPerson(row->fromName, row->fromEmail);
        m_from->setText(senderName);
        m_subject->setText(row->subject.empty() ? tr("(no subject)") : row->subject);
        std::string to = tr("To: %1", {row->toList});
        if (!row->ccList.empty())
            to += "   " + tr("Cc: %1", {row->ccList});
        m_to->setText(to);
        m_date->setText(formatDate(row->date, true));

        m_flag->setToolTip(row->flagged() ? tr("Unflag") : tr("Flag"));
        m_flag->setIcon(row->flagged() ? "mail-flag-fill" : "mail-flag"); // el icono refleja el estado
        // el icono muestra la accion disponible: sobre abierto = marcar como leido
        m_read->setToolTip(row->unread() ? tr("Mark as Read") : tr("Mark as Unread"));
        m_read->setIcon(row->unread() ? "mail-envelope-open" : "mail-envelope");
        m_delete->setToolTip(m_controller.inTrash() ? tr("Delete Permanently") : tr("Delete"));

        mailcore::StoredBody body;
        if (m_controller.selectedBody(body)) {
            showBody(row->id, body);
            showAttachments(body.attachments);
        } else {
            m_body->setText(tr("Loading message…"));
            m_body->setVisible(true);
            showHtml(false);
            m_viewBar->setVisible(false);
            hideAttachments();
        }
    }

private:
    // Boton de solo icono con tooltip (como la barra de Mail de macOS).
    IconButton* tool(const std::string& icon, const std::string& tip, std::function<void()> action, bool /*needsMessage*/ = true)
    {
        auto* button = m_toolbar->addChild<IconButton>(icon);
        button->setToolTip(tip);
        button->onClicked = std::move(action);
        return button;
    }

    void gap()
    {
        auto* spacer = m_toolbar->addChild<View>();
        spacer->setLayoutHints({.preferredWidth = 12});
    }

    static void call(const std::function<void()>& action)
    {
        if (action)
            action();
    }

    void showHtml(bool visible)
    {
#ifdef CUTEFISH_MAIL_WEBKIT
        m_html->setVisible(visible);
        m_html->setPageVisible(visible); // no renderizar lo que no se ve
#else
        (void)visible;
#endif
    }

    void showBody(int64_t messageId, const mailcore::StoredBody& body)
    {
        (void)messageId; // solo lo usa el visor HTML (compilacion con WebKit)
        const bool htmlAvailable = !body.html.empty() && m_htmlOk;
#ifdef CUTEFISH_MAIL_WEBKIT
        if (htmlAvailable && !m_forceText) {
            const bool allowRemote = m_remoteAllowedFor == messageId;
            const mailcore::HtmlDocument doc = mailcore::prepareHtml(body.html, allowRemote);
            const int64_t key = messageId * 2 + (allowRemote ? 1 : 0);
            if (key != m_loadedKey) { // no recargar la pagina en cada refresco de la lista
                m_html->loadHtml(doc.html);
                m_loadedKey = key;
            }
            m_body->setVisible(false);
            showHtml(true);
            m_remoteLabel->setVisible(doc.hasRemoteContent && !allowRemote);
            m_loadRemote->setVisible(doc.hasRemoteContent && !allowRemote);
            m_toggle->setText(tr("View as Text"));
            m_toggle->setIcon("mail-text");
            m_toggle->setVisible(true);
            m_viewBar->setVisible(true);
            return;
        }
#endif
        m_loadedKey = -1;
        showHtml(false);
        m_body->setVisible(true);
        constexpr size_t kMaxShown = 2 * 1024 * 1024; // un cuerpo gigante no debe congelar ni agotar la memoria del widget
        m_body->setText(body.text.empty() ? tr("(message has no text content)")
                        : body.text.size() > kMaxShown
                            ? mailcore::clampUtf8(body.text, kMaxShown) + "\n\n" + tr("[Message truncated: too long to display]")
                            : body.text);
        m_remoteLabel->setVisible(false);
        m_loadRemote->setVisible(false);
        m_toggle->setText(tr("View as HTML"));
        m_toggle->setIcon("mail-code");
        m_toggle->setVisible(htmlAvailable);
        m_viewBar->setVisible(htmlAvailable);
    }

    void hideAttachments()
    {
        m_attachmentInfo.clear();
        for (IconButton* b : m_attachmentButtons)
            b->setVisible(false);
        m_attachments->setVisible(false);
    }

    void showAttachments(const std::vector<mailcore::AttachmentInfo>& list)
    {
        m_attachmentInfo = list;
        m_attachments->setVisible(!list.empty());
        for (size_t i = 0; i < m_attachmentButtons.size(); ++i) {
            IconButton* b = m_attachmentButtons[i];
            if (i < list.size()) {
                b->setText(tr("Save %1 (%2)", {list[i].filename, humanSize(list[i].size)}));
                b->setVisible(true);
            } else {
                b->setVisible(false);
            }
        }
    }

    void chooseSaveLocation(int slot)
    {
        if (size_t(slot) >= m_attachmentInfo.size())
            return;
        const mailcore::AttachmentInfo info = m_attachmentInfo[size_t(slot)];
        m_chooser = std::make_unique<FileChooser>(window());
        m_chooser->setMode(FileChooser::Mode::SaveFile);
        m_chooser->setTitle(tr("Save Attachment"));
        m_chooser->setCurrentFile(cutefish::base::paths::userDirectory(cutefish::base::paths::UserDirectory::Downloads)
                                  + "/" + info.filename);
        m_chooser->onAccepted = [this, index = info.index](const std::vector<std::string>& paths, const std::string&) {
            if (!paths.empty())
                m_controller.saveAttachment(index, paths.front());
        };
        m_chooser->open();
    }

    AppController& m_controller;
    Actions& m_actions;
    Band* m_toolbar;
    IconButton *m_read, *m_reply, *m_replyAll, *m_forward, *m_flag, *m_delete;
    SearchField* m_search;
    bool m_syncingSearch = false;
    Label* m_placeholder;
    Column* m_content;
    AvatarView* m_avatar;
    Label *m_from, *m_subject, *m_to, *m_date;
    Row* m_attachments;
    std::vector<IconButton*> m_attachmentButtons;
    std::vector<mailcore::AttachmentInfo> m_attachmentInfo;
    TextArea* m_body;
    Row* m_viewBar;
    Label* m_remoteLabel;
    IconButton* m_loadRemote;
    IconButton* m_toggle;
    bool m_forceText = false;
    int64_t m_remoteAllowedFor = 0; // el permiso de imagenes remotas es por mensaje
    int64_t m_loadedKey = -1;
    bool m_htmlOk = false;
#ifdef CUTEFISH_MAIL_WEBKIT
    HtmlView* m_html = nullptr;
#endif
    std::unique_ptr<FileChooser> m_chooser;
};

} // namespace mail
