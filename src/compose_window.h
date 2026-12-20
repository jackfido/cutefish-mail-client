// Ventana de redaccion: nuevo mensaje, responder, reenviar.
#pragma once

#include <utility>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app_controller.h"
#include "form_helpers.h"
#include "ui/application.h"
#include "ui/button.h"
#include "ui/combo_box.h"
#include "ui/dialog_window.h"
#include "ui/file_chooser.h"
#include "ui/keys.h"
#include "ui/text_area.h"
#include "ui/window.h"
#include "ui/window_header.h"

namespace mail {

using namespace cutefish::ui;

class ComposeView : public Column
{
public:
    std::function<void()> onSent;

    ComposeView(AppController& controller, ComposeDraft draft)
        : m_controller(controller)
        , m_draft(std::move(draft))
        , m_attachments(m_draft.attachments)
    {
        auto* header = addChild<WindowHeader>();
        header->setLayoutHints({.fillWidth = true});
        auto* title = header->setContent<Label>(m_draft.subject.empty() ? "Nuevo mensaje" : m_draft.subject);
        title->setWeight(600);
        title->setTextAlignment(Label::TextAlignment::Center);
        title->setVerticallyCentered(true);

        auto* form = addChild<Column>();
        form->setMargins({16, 12, 16, 4});
        form->setSpacing(6);
        form->setLayoutHints({.fillWidth = true});

        // Cuenta remitente
        Row* fromRow = addFormRow(form, "De:", 70);
        m_from = fromRow->addChild<ComboBox>();
        m_from->setLayoutHints({.fillWidth = true});
        std::vector<std::string> titles;
        int current = 0;
        for (const mailcore::Account& a : m_controller.accounts()) {
            m_accountIds.push_back(a.id);
            titles.push_back(a.displayName.empty() ? a.email : a.displayName + " <" + a.email + ">");
            if (a.id == m_draft.accountId)
                current = int(titles.size()) - 1;
        }
        m_from->setItems(titles);
        m_from->setCurrentIndex(current);

        m_to = addTextField(form, "Para:", 70);
        m_cc = addTextField(form, "Cc:", 70);
        m_bcc = addTextField(form, "Cco:", 70);
        m_subject = addTextField(form, "Asunto:", 70);
        m_to->setText(m_draft.to);
        m_cc->setText(m_draft.cc);
        m_bcc->setText(m_draft.bcc);
        m_subject->setText(m_draft.subject);

        m_attachRow = form->addChild<Row>();
        m_attachRow->setSpacing(6);
        m_attachRow->setLayoutHints({.fillWidth = true});
        m_attachRow->setVisible(false);

        m_body = addChild<TextArea>(m_draft.body);
        m_body->setPadding({16, 8, 16, 8});
        m_body->setLayoutHints({.fillWidth = true, .fillHeight = true});

        m_status = addChild<Label>();
        m_status->setFontSize(12);
        m_status->setLayoutHints({.fillWidth = true, .margins = {16, 0, 16, 0}});
        m_status->setVisible(false);

        auto* bar = addChild<Row>();
        bar->setMargins({16, 8, 16, 12});
        bar->setSpacing(8);
        bar->setLayoutHints({.fillWidth = true});
        m_attach = bar->addChild<Button>("Adjuntar…");
        m_attach->onClicked = [this] { chooseFiles(); };
        bar->addStretch();
        m_send = bar->addChild<Button>("Enviar");
        m_send->onClicked = [this] { send(); };

        m_initialBody = m_body->text();
        refreshAttachments();
        if (m_to->text().empty())
            m_to->setFocus();
        else
            m_body->setFocus();
    }

    bool isDirty() const
    {
        return m_body->text() != m_initialBody || !m_to->text().empty() || !m_cc->text().empty()
               || !m_bcc->text().empty() || m_subject->text() != m_draft.subject
               || m_attachments.size() != m_draft.attachments.size();
    }

    bool isSending() const { return m_sending; }

    void send()
    {
        if (m_sending)
            return;
        if (m_accountIds.empty()) {
            showError("No hay ninguna cuenta configurada.");
            return;
        }
        const int index = m_from->currentIndex();
        const std::string accountId = m_accountIds[size_t(index < 0 ? 0 : index)];

        mailcore::OutgoingMessage message;
        const struct {
            const std::string& text;
            std::vector<mailcore::Address>& out;
            const char* name;
        } lists[] = {{m_to->text(), message.to, "Para"}, {m_cc->text(), message.cc, "Cc"},
                     {m_bcc->text(), message.bcc, "Cco"}};
        for (const auto& l : lists) {
            l.out = mailcore::parseAddressList(l.text);
            if (!l.text.empty() && l.out.empty()) {
                showError(std::string("Dirección no válida en el campo ") + l.name + ".");
                return;
            }
        }
        if (message.to.empty() && message.cc.empty() && message.bcc.empty()) {
            showError("Indica al menos un destinatario.");
            return;
        }
        message.subject = m_subject->text();
        message.body = m_body->text();
        message.inReplyTo = m_draft.inReplyTo;
        message.references = m_draft.references;
        message.attachments = m_attachments;

        setSending(true);
        m_controller.send(accountId, std::move(message), [this](bool ok, const std::string& text) {
            if (!ok) {
                setSending(false);
                showError("No se pudo enviar: " + text);
                return;
            }
            if (!text.empty() && m_controller.onStatus)
                m_controller.onStatus(text, false); // aviso (p. ej. fallo al guardar en Enviados)
            else if (m_controller.onStatus)
                m_controller.onStatus("Mensaje enviado", false);
            if (onSent)
                onSent();
        });
    }

private:
    void setSending(bool sending)
    {
        m_sending = sending;
        m_send->setEnabled(!sending);
        m_attach->setEnabled(!sending);
        if (sending) {
            m_status->setText("Enviando…");
            m_status->setColor(Theme::current().disabledText);
            m_status->setVisible(true);
        }
    }

    void showError(const std::string& text)
    {
        m_status->setText(text);
        m_status->setColor(Color::rgb(0xD73A32));
        m_status->setVisible(true);
    }

    void chooseFiles()
    {
        m_chooser = std::make_unique<FileChooser>(window());
        m_chooser->setMode(FileChooser::Mode::OpenFiles);
        m_chooser->setTitle("Adjuntar archivos");
        m_chooser->onAccepted = [this](const std::vector<std::string>& paths, const std::string&) {
            for (const std::string& path : paths)
                addAttachment(path);
            refreshAttachments();
        };
        m_chooser->open();
    }

    void addAttachment(const std::string& path)
    {
        constexpr size_t kLimit = 25 * 1024 * 1024;
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            showError("No se pudo leer " + path);
            return;
        }
        const std::streamsize size = in.tellg();
        if (size < 0 || size_t(size) > kLimit) {
            showError("El archivo supera el límite de 25 MB: " + path);
            return;
        }
        in.seekg(0);
        mailcore::Attachment a;
        const size_t slash = path.find_last_of('/');
        a.filename = slash == std::string::npos ? path : path.substr(slash + 1);
        a.contentType = contentTypeFor(a.filename);
        a.data.resize(size_t(size));
        in.read(a.data.data(), size);
        m_attachments.push_back(std::move(a));
    }

    void refreshAttachments()
    {
        for (View* chip : m_chips)
            m_attachRow->takeChild(chip);
        m_chips.clear();
        for (size_t i = 0; i < m_attachments.size(); ++i) {
            auto* chip = m_attachRow->addChild<Button>(m_attachments[i].filename + "  ✕");
            chip->onClicked = [this, i] {
                if (i < m_attachments.size() && !m_sending) {
                    m_attachments.erase(m_attachments.begin() + long(i));
                    // se destruye el boton que acaba de ejecutar este callback: diferir
                    Application::instance()->loop().post([this] { refreshAttachments(); });
                }
            };
            m_chips.push_back(chip);
        }
        m_attachRow->setVisible(!m_attachments.empty());
    }

    AppController& m_controller;
    ComposeDraft m_draft;
    std::vector<std::string> m_accountIds;
    ComboBox* m_from;
    TextField* m_to;
    TextField* m_cc;
    TextField* m_bcc;
    TextField* m_subject;
    Row* m_attachRow;
    TextArea* m_body;
    Label* m_status;
    Button* m_attach;
    Button* m_send;
    std::string m_initialBody;
    std::vector<mailcore::Attachment> m_attachments;
    std::vector<View*> m_chips;
    std::unique_ptr<FileChooser> m_chooser;
    bool m_sending = false;
};

class ComposeWindow
{
public:
    // `onFinished` se llama cuando la ventana debe destruirse (el dueno la libera).
    ComposeWindow(AppController& controller, ComposeDraft draft, std::function<void(ComposeWindow*)> onFinished)
        : m_onFinished(std::move(onFinished))
        , m_window(std::make_unique<Window>())
    {
        m_window->setTitle("Nuevo mensaje");
        m_window->setMinimumSize({560, 420});
        m_window->resize({720, 620});

        auto view = std::make_unique<ComposeView>(controller, std::move(draft));
        m_view = view.get();
        m_view->onSent = [this] { m_onFinished(this); };
        m_window->setContentView(std::move(view));

        m_window->onCloseRequested = [this] { requestClose(); };
        m_window->addShortcut(ControlModifier, key::Return, [this] { m_view->send(); });
        m_window->addShortcut(0, key::Escape, [this] { requestClose(); });
    }

    void show() { m_window->show(); }

private:
    void requestClose()
    {
        if (m_view->isSending())
            return;
        if (!m_view->isDirty()) {
            m_onFinished(this);
            return;
        }
        m_confirm = std::make_unique<ConfirmDialog>(m_window.get(), "¿Descartar este mensaje?",
                                                    "Se perderá lo que has escrito.");
        m_confirm->setConfirmText("Descartar");
        m_confirm->setCancelText("Seguir editando");
        m_confirm->setDestructive(true);
        m_confirm->onAccepted = [this] { m_onFinished(this); };
        m_confirm->show();
    }

    std::function<void(ComposeWindow*)> m_onFinished;
    std::unique_ptr<Window> m_window;
    ComposeView* m_view = nullptr;
    std::unique_ptr<ConfirmDialog> m_confirm;
};

} // namespace mail
