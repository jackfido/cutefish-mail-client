// Panel derecho: lector de mensaje con acciones y adjuntos.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "actions.h"
#include "app_controller.h"
#include "base/paths.h"
#include "ui/button.h"
#include "ui/file_chooser.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/text_area.h"
#include "ui/theme.h"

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

class Reader : public Column
{
public:
    static constexpr int kMaxAttachmentButtons = 6;

    Reader(AppController& controller, Actions& actions)
        : m_controller(controller)
        , m_actions(actions)
    {
        setMargins({24, 16, 24, 16});
        setSpacing(8);

        m_subject = addChild<Label>();
        m_subject->setFontSize(20);
        m_subject->setWeight(600);
        m_subject->setWrap(true);
        m_subject->setLayoutHints({.fillWidth = true});

        m_from = addChild<Label>();
        m_from->setLayoutHints({.fillWidth = true});
        m_to = addChild<Label>();
        m_to->setFontSize(12);
        m_to->setColor(Theme::current().disabledText);
        m_to->setLayoutHints({.fillWidth = true});
        m_date = addChild<Label>();
        m_date->setFontSize(12);
        m_date->setColor(Theme::current().disabledText);
        m_date->setLayoutHints({.fillWidth = true});

        m_toolbar = addChild<Row>();
        m_toolbar->setSpacing(8);
        m_toolbar->setLayoutHints({.fillWidth = true});
        m_reply = addButton("Responder", [this] { call(m_actions.reply); });
        m_replyAll = addButton("Responder a todos", [this] { call(m_actions.replyAll); });
        m_forward = addButton("Reenviar", [this] { call(m_actions.forward); });
        m_flag = addButton("Destacar", [this] { call(m_actions.toggleFlagged); });
        m_delete = addButton("Eliminar", [this] { call(m_actions.remove); });

        m_attachments = addChild<Row>();
        m_attachments->setSpacing(8);
        m_attachments->setLayoutHints({.fillWidth = true});
        for (int i = 0; i < kMaxAttachmentButtons; ++i) {
            auto* button = m_attachments->addChild<Button>();
            button->onClicked = [this, i] { chooseSaveLocation(i); };
            button->setVisible(false);
            m_attachmentButtons.push_back(button);
        }

        m_body = addChild<TextArea>();
        m_body->setReadOnly(true);
        m_body->setFrameVisible(false);
        m_body->setWrapMode(TextArea::WrapMode::WordWrap);
        m_body->setLayoutHints({.fillWidth = true, .fillHeight = true});

        update();
    }

    void update()
    {
        const std::optional<mailcore::MessageRow> row = m_controller.selected();
        const bool has = row.has_value();
        for (View* v : std::initializer_list<View*>{m_from, m_to, m_date, m_toolbar})
            v->setVisible(has);

        if (!has) {
            m_subject->setText(m_controller.accounts().empty() ? "Añade una cuenta para empezar"
                                                                : "Ningún mensaje seleccionado");
            m_body->setText({});
            hideAttachments();
            return;
        }

        m_subject->setText(row->subject.empty() ? "(sin asunto)" : row->subject);
        m_from->setText("De: " + (row->fromName.empty() ? row->fromEmail : row->fromName + " <" + row->fromEmail + ">"));
        std::string to = "Para: " + row->toList;
        if (!row->ccList.empty())
            to += "   Cc: " + row->ccList;
        m_to->setText(to);
        m_date->setText(formatDate(row->date, true));
        m_flag->setText(row->flagged() ? "Quitar destacado" : "Destacar");
        m_delete->setText(m_controller.inTrash() ? "Eliminar definitivamente" : "Eliminar");

        mailcore::StoredBody body;
        if (m_controller.selectedBody(body)) {
            m_body->setText(body.text.empty() ? "(mensaje sin contenido de texto)" : body.text);
            showAttachments(body.attachments);
        } else {
            m_body->setText("Cargando mensaje…");
            hideAttachments();
        }
    }

private:
    Button* addButton(const std::string& text, std::function<void()> action)
    {
        auto* button = m_toolbar->addChild<Button>(text);
        button->onClicked = std::move(action);
        return button;
    }

    static void call(const std::function<void()>& action)
    {
        if (action)
            action();
    }

    void hideAttachments()
    {
        m_attachmentInfo.clear();
        for (Button* b : m_attachmentButtons)
            b->setVisible(false);
        m_attachments->setVisible(false);
    }

    void showAttachments(const std::vector<mailcore::AttachmentInfo>& list)
    {
        m_attachmentInfo = list;
        m_attachments->setVisible(!list.empty());
        for (size_t i = 0; i < m_attachmentButtons.size(); ++i) {
            Button* b = m_attachmentButtons[i];
            if (i < list.size()) {
                b->setText("Guardar " + list[i].filename + " (" + humanSize(list[i].size) + ")");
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
        m_chooser->setTitle("Guardar adjunto");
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
    Label* m_subject;
    Label* m_from;
    Label* m_to;
    Label* m_date;
    Row* m_toolbar;
    Button* m_reply;
    Button* m_replyAll;
    Button* m_forward;
    Button* m_flag;
    Button* m_delete;
    Row* m_attachments;
    std::vector<Button*> m_attachmentButtons;
    std::vector<mailcore::AttachmentInfo> m_attachmentInfo;
    TextArea* m_body;
    std::unique_ptr<FileChooser> m_chooser;
};

} // namespace mail
