// Panel derecho: lector de mensaje (solo texto plano por ahora).
#pragma once

#include "mail_data.h"
#include "ui/button.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/text_area.h"
#include "ui/theme.h"

namespace mail {

using namespace cutefish::ui;

class Reader : public Column
{
public:
    Reader()
    {
        setMargins({24, 16, 24, 16});
        setSpacing(8);

        m_subject = addChild<Label>();
        m_subject->setFontSize(20);
        m_subject->setWeight(600);
        m_subject->setLayoutHints({.fillWidth = true});

        m_from = addChild<Label>();
        m_from->setLayoutHints({.fillWidth = true});

        m_date = addChild<Label>();
        m_date->setFontSize(12);
        m_date->setColor(Theme::current().disabledText);
        m_date->setLayoutHints({.fillWidth = true});

        auto* actions = addChild<Row>();
        actions->setSpacing(8);
        actions->setLayoutHints({.fillWidth = true});
        m_reply = actions->addChild<Button>("Responder");
        m_forward = actions->addChild<Button>("Reenviar");
        m_delete = actions->addChild<Button>("Eliminar");
        // TODO: conectar onClicked cuando exista el composer y el cliente IMAP.

        m_body = addChild<TextArea>();
        m_body->setReadOnly(true);
        m_body->setFrameVisible(false);
        m_body->setWrapMode(TextArea::WrapMode::WordWrap);
        m_body->setLayoutHints({.fillWidth = true, .fillHeight = true});

        show(nullptr);
    }

    void show(const Message* message)
    {
        const bool has = message != nullptr;
        m_reply->setEnabled(has);
        m_forward->setEnabled(has);
        m_delete->setEnabled(has);
        m_subject->setText(has ? message->subject : "Ningun mensaje seleccionado");
        m_from->setText(has ? "De: " + message->from : "");
        m_date->setText(has ? message->date : "");
        m_body->setText(has ? message->body : "");
    }

private:
    Label* m_subject;
    Label* m_from;
    Label* m_date;
    Button* m_reply;
    Button* m_forward;
    Button* m_delete;
    TextArea* m_body;
};

} // namespace mail
