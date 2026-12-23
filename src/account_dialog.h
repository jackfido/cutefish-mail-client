// Dialogo de configuración de cuenta: alta, edicion, prueba de conexión y baja.
#pragma once

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
#include <memory>
#include <optional>
#include <string>

#include "app_controller.h"
#include "icon_button.h"
#include "tr.h"
#include "core/log.h"
#include "form_helpers.h"
#include "ui/button.h"
#include "ui/check_box.h"
#include "ui/combo_box.h"
#include "ui/dialog_window.h"
#include "ui/scroll_view.h"
#include "ui/text_area.h"

namespace mail {

using namespace cutefish::ui;

class AccountForm : public Column
{
public:
    std::function<void()> onDone;

    AccountForm(AppController& controller, std::optional<mailcore::Account> existing)
        : m_controller(controller)
        , m_existing(std::move(existing))
    {
        // Estructura tipo "sheet" de macOS: los campos se desplazan; el estado y los botones quedan fijos abajo.
        setMargins({0, 0, 0, 0});
        setSpacing(0);
        auto* scroll = addChild<ScrollView>();
        scroll->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_fields = scroll->setContent<Column>();
        m_fields->setMargins({20, 8, 20, 12});
        m_fields->setSpacing(8);

        m_name = addTextField(m_fields, tr("Name"));
        m_email = addTextField(m_fields, tr("Email"));
        m_password = addTextField(m_fields, tr("Password"), 120, true);
        m_hint = m_fields->addChild<Label>();
        m_hint->setFontSize(12);
        m_hint->setWrap(true);
        m_hint->setColor(Theme::current().disabledText);
        m_hint->setLayoutHints({.fillWidth = true});
        m_hint->setVisible(false);

        addSection(tr("Incoming Server"));
        auto* protocolRow = addFormRow(m_fields, tr("Protocol"));
        m_protocol = protocolRow->addChild<ComboBox>(std::vector<std::string>{"IMAP", "POP3"});
        m_protocol->setLayoutHints({.fillWidth = true});
        m_protocol->onActivated = [this](int) { protocolChanged(); };
        m_imapHost = addTextField(m_fields, tr("Server"));
        auto* imapRow = addFormRow(m_fields, tr("Port / security"));
        m_imapPort = imapRow->addChild<TextField>();
        m_imapPort->setLayoutHints({.preferredWidth = 80});
        m_imapSecurity = imapRow->addChild<ComboBox>(securityItems());
        m_imapSecurity->setLayoutHints({.fillWidth = true});

        addSection(tr("Outgoing Server (SMTP)"));
        m_smtpHost = addTextField(m_fields, tr("Server"));
        auto* smtpRow = addFormRow(m_fields, tr("Port / security"));
        m_smtpPort = smtpRow->addChild<TextField>();
        m_smtpPort->setLayoutHints({.preferredWidth = 80});
        m_smtpSecurity = smtpRow->addChild<ComboBox>(securityItems());
        m_smtpSecurity->setLayoutHints({.fillWidth = true});

        addSection(tr("Advanced"));
        m_username = addTextField(m_fields, tr("Username"));
        m_username->setPlaceholder(tr("(same as email)"));
        auto* sigRow = addFormRow(m_fields, tr("Signature"));
        m_signature = sigRow->addChild<TextArea>();
        m_signature->setLayoutHints({.fillWidth = true, .preferredHeight = 64});
        m_leave = m_fields->addChild<CheckBox>(tr("Leave a copy of messages on the server (POP3)"));
        m_leave->setChecked(true);
        m_leave->setVisible(false);
        m_fileSecret = m_fields->addChild<CheckBox>(tr("Save the password in a local file, unencrypted (user permissions only)"));
        m_fileSecret->setVisible(false); // solo aparece si el llavero del sistema falla
        m_insecure = m_fields->addChild<CheckBox>(tr("Accept unverified certificates (self-hosted servers)"));
        m_plain = m_fields->addChild<CheckBox>(tr("Allow unencrypted password (local testing only)"));

        auto* footer = addChild<Column>();
        footer->setMargins({20, 10, 20, 16});
        footer->setSpacing(8);
        footer->setLayoutHints({.fillWidth = true});

        m_status = footer->addChild<Label>();
        m_status->setWrap(true);
        m_status->setFontSize(12);
        m_status->setLayoutHints({.fillWidth = true});
        m_status->setVisible(false);

        auto* buttons = footer->addChild<Row>();
        buttons->setSpacing(8);
        buttons->setLayoutHints({.fillWidth = true});
        if (m_existing) {
            m_remove = buttons->addChild<IconButton>("mail-trash", tr("Delete Account"));
            m_remove->onClicked = [this] { confirmRemove(); };
        }
        buttons->addStretch();
        m_test = buttons->addChild<IconButton>("mail-plug", tr("Test Connection"));
        m_test->onClicked = [this] { test(); };
        auto* cancel = buttons->addChild<IconButton>("mail-close", tr("Cancel"));
        cancel->onClicked = [this] { finish(); };
        m_save = buttons->addChild<IconButton>("mail-save", tr("Save"));
        m_save->onClicked = [this] { save(); };

        load();

        m_email->onEditingFinished = [this] { applyPreset(); };
        // Puertos estandar: la seguridad habitual se ajusta sola (se puede cambiar despues)
        m_imapPort->onEditingFinished = [this] {
            const std::string p = trimmed(m_imapPort->text());
            if (p == "993" || p == "995") m_imapSecurity->setCurrentIndex(0);
            else if (p == "143" || p == "110") m_imapSecurity->setCurrentIndex(1);
            if (!isPop() && (p == "995" || p == "110"))
                setStatus(tr("Port %1 is a POP3 port: switch the protocol to POP3 or use 993 (SSL/TLS) / 143 (STARTTLS).", {p}), true);
            else if (isPop() && (p == "993" || p == "143"))
                setStatus(tr("Port %1 is an IMAP port: switch the protocol to IMAP or use 995 (SSL/TLS) / 110 (STARTTLS).", {p}), true);
        };
        m_smtpPort->onEditingFinished = [this] {
            const std::string p = trimmed(m_smtpPort->text());
            if (p == "465") m_smtpSecurity->setCurrentIndex(0);
            else if (p == "587" || p == "25") m_smtpSecurity->setCurrentIndex(1);
        };
        for (TextField* f : {m_imapHost, m_smtpHost})
            f->onTextEdited = [this] { m_hostsTouched = true; };
    }

private:
    static std::vector<std::string> securityItems() { return {"SSL/TLS", "STARTTLS", tr("None")}; }
    static int securityIndex(mailcore::Security s)
    {
        return s == mailcore::Security::Tls ? 0 : s == mailcore::Security::StartTls ? 1 : 2;
    }
    static mailcore::Security securityFromIndex(int i)
    {
        return i == 0 ? mailcore::Security::Tls : i == 1 ? mailcore::Security::StartTls : mailcore::Security::None;
    }

    bool isPop() const { return m_protocol->currentIndex() == 1; }

    void protocolChanged()
    {
        const bool pop = isPop();
        m_leave->setVisible(pop);
        // puertos habituales del protocolo elegido, si aun tienen un valor estandar
        const std::string p = trimmed(m_imapPort->text());
        if (p.empty() || p == "993" || p == "995" || p == "143" || p == "110") {
            m_imapPort->setText(pop ? "995" : "993");
            m_imapSecurity->setCurrentIndex(0);
        }
        // pop.dominio <-> imap.dominio
        const std::string host = trimmed(m_imapHost->text());
        if (pop && host.rfind("imap.", 0) == 0)
            m_imapHost->setText("pop." + host.substr(5));
        else if (!pop && host.rfind("pop.", 0) == 0)
            m_imapHost->setText("imap." + host.substr(4));
        setStatus("", false);
    }

    void addSection(const std::string& title)
    {
        auto* label = m_fields->addChild<Label>(title);
        label->setWeight(600);
        label->setLayoutHints({.fillWidth = true, .margins = {0, 8, 0, 0}});
    }

    void load()
    {
        if (!m_existing) {
            m_imapPort->setText("993");
            m_smtpPort->setText("587");
            m_imapSecurity->setCurrentIndex(0);
            m_smtpSecurity->setCurrentIndex(1);
            return;
        }
        const mailcore::Account& a = *m_existing;
        m_protocol->setCurrentIndex(a.protocol == mailcore::Protocol::Pop3 ? 1 : 0);
        m_leave->setChecked(a.leaveOnServer);
        m_leave->setVisible(a.protocol == mailcore::Protocol::Pop3);
        m_name->setText(a.displayName);
        m_email->setText(a.email);
        m_password->setPlaceholder(tr("(unchanged)"));
        m_imapHost->setText(a.imapHost);
        m_imapPort->setText(std::to_string(a.imapPort));
        m_imapSecurity->setCurrentIndex(securityIndex(a.imapSecurity));
        m_smtpHost->setText(a.smtpHost);
        m_smtpPort->setText(std::to_string(a.smtpPort));
        m_smtpSecurity->setCurrentIndex(securityIndex(a.smtpSecurity));
        m_username->setText(a.username == a.email ? std::string() : a.username);
        m_signature->setText(a.signature);
        m_insecure->setChecked(a.acceptInvalidCertificate);
        m_plain->setChecked(a.allowPlaintextLogin);
        m_hostsTouched = true;
    }

    void applyPreset()
    {
        const auto preset = mailcore::accountPreset(m_email->text());
        if (!preset)
            return;
        if (!m_hostsTouched || (m_imapHost->text().empty() && m_smtpHost->text().empty())) {
            std::string incoming = preset->imapHost;
            if (isPop() && incoming.rfind("imap.", 0) == 0)
                incoming = "pop." + incoming.substr(5);
            m_imapHost->setText(incoming);
            m_smtpHost->setText(preset->smtpHost);
        }
        const std::string& host = preset->imapHost;
        const bool needsAppPassword = host.find("gmail") != std::string::npos
                                      || host.find("outlook") != std::string::npos
                                      || host.find("yahoo") != std::string::npos
                                      || host.find("mail.me.com") != std::string::npos;
        m_hint->setText(tr("This provider requires an app password (not your regular password), created in your account's "
                           "security settings. OAuth2 sign-in is not supported yet."));
        m_hint->setVisible(needsAppPassword);
    }

    std::optional<mailcore::Account> readForm(std::string& error)
    {
        mailcore::Account a = m_existing.value_or(mailcore::Account{});
        a.displayName = trimmed(m_name->text());
        a.email = trimmed(m_email->text());
        a.username = trimmed(m_username->text()).empty() ? a.email : trimmed(m_username->text());
        a.protocol = isPop() ? mailcore::Protocol::Pop3 : mailcore::Protocol::Imap;
        a.leaveOnServer = m_leave->isChecked();
        a.imapHost = lowered(trimmed(m_imapHost->text()));
        a.smtpHost = lowered(trimmed(m_smtpHost->text()));
        a.imapSecurity = securityFromIndex(m_imapSecurity->currentIndex());
        a.smtpSecurity = securityFromIndex(m_smtpSecurity->currentIndex());
        a.signature = m_signature->text();
        a.acceptInvalidCertificate = m_insecure->isChecked();
        a.allowPlaintextLogin = m_plain->isChecked();

        auto port = [&](const std::string& text, const char* what, uint16_t& out) {
            try {
                const int v = std::stoi(text);
                if (v < 1 || v > 65535)
                    throw std::out_of_range("puerto");
                out = uint16_t(v);
                return true;
            } catch (...) {
                error = tr("Invalid %1 port", {what});
                return false;
            }
        };
        if (a.email.find('@') == std::string::npos) {
            error = tr("Enter a valid email address");
            return std::nullopt;
        }
        if (a.imapHost.empty() || a.smtpHost.empty()) {
            error = tr("Enter the incoming and outgoing servers");
            return std::nullopt;
        }
        if (!port(trimmed(m_imapPort->text()), "IMAP", a.imapPort) || !port(trimmed(m_smtpPort->text()), "SMTP", a.smtpPort))
            return std::nullopt;
        if (!isPop() && (a.imapPort == 995 || a.imapPort == 110)) {
            error = tr("Port %1 is a POP3 port. Switch the protocol to POP3, or use IMAP: 993 (SSL/TLS) or 143 (STARTTLS).", {std::to_string(a.imapPort)});
            return std::nullopt;
        }
        if (isPop() && (a.imapPort == 993 || a.imapPort == 143)) {
            error = tr("Port %1 is an IMAP port. Switch the protocol to IMAP, or use POP3: 995 (SSL/TLS) or 110 (STARTTLS).", {std::to_string(a.imapPort)});
            return std::nullopt;
        }
        if (a.smtpPort == 993 || a.smtpPort == 143 || a.smtpPort == 995 || a.smtpPort == 110) {
            error = tr("Port %1 is for receiving mail. To send, use 465 (SSL/TLS) or 587 (STARTTLS).", {std::to_string(a.smtpPort)});
            return std::nullopt;
        }
        if (a.displayName.empty())
            a.displayName = a.email.substr(0, a.email.find('@'));
        return a;
    }

    void setStatus(const std::string& text, bool error)
    {
        m_status->setText(text);
        m_status->setColor(error ? Color::rgb(0xD73A32) : Theme::current().disabledText);
        m_status->setVisible(!text.empty());
    }

    void setBusy(bool busy)
    {
        m_save->setEnabled(!busy);
        m_test->setEnabled(!busy);
    }

    void test()
    {
        std::string error;
        const auto account = readForm(error);
        if (!account) {
            setStatus(error, true);
            return;
        }
        if (m_password->text().empty() && !m_existing) {
            setStatus(tr("Enter the password"), true);
            return;
        }
        std::string password = mailcore::normalizePassword(*account, m_password->text());
        if (password.empty() && m_existing) {
            setStatus(tr("Enter the password to test the connection"), true);
            return;
        }
        setBusy(true);
        setStatus(tr("Testing connection…"), false);
        m_controller.testAccount(*account, password, [this](bool ok, const std::string& message) {
            setBusy(false);
            setStatus(ok ? tr("Connection successful (incoming and outgoing servers)")
                         : message + "\n\n" + tr("Technical details in: %1", {mailcore::logFilePath()}),
                      !ok);
        });
    }

    void save()
    {
        std::string error;
        auto account = readForm(error);
        if (!account) {
            setStatus(error, true);
            return;
        }
        if (!m_existing && m_password->text().empty()) {
            setStatus(tr("Enter the password"), true);
            return;
        }
        const bool allowFile = m_fileSecret->isChecked();
        const bool ok = m_existing ? m_controller.updateAccount(*account, mailcore::normalizePassword(*account, m_password->text()), allowFile, error)
                                   : !m_controller.addAccount(*account, mailcore::normalizePassword(*account, m_password->text()), allowFile, error).empty();
        if (!ok) {
            if (error.rfind("KEYRING:", 0) == 0) {
                error = error.substr(8);
                m_fileSecret->setVisible(true); // pedir permiso explicito para el archivo local
            }
            setStatus(error + "\n\n" + tr("Technical details in: %1", {mailcore::logFilePath()}), true);
            return;
        }
        finish();
    }

    void confirmRemove()
    {
        m_confirm = std::make_unique<ConfirmDialog>(window(), tr("Delete account?"),
                                                    tr("The account, its saved password and the cached mail will be "
                                                       "deleted. Messages on the server are not touched."));
        m_confirm->setConfirmText(tr("Delete"));
        m_confirm->setDestructive(true);
        m_confirm->onAccepted = [this] {
            std::string error;
            if (m_controller.removeAccount(m_existing->id, error))
                finish();
            else
                setStatus(error, true);
        };
        m_confirm->show();
    }

    void finish()
    {
        if (onDone)
            onDone();
    }

    AppController& m_controller;
    std::optional<mailcore::Account> m_existing;
    TextField *m_name, *m_email, *m_password, *m_imapHost, *m_imapPort, *m_smtpHost, *m_smtpPort, *m_username;
    ComboBox *m_imapSecurity, *m_smtpSecurity;
    TextArea* m_signature;
    CheckBox *m_insecure, *m_plain, *m_fileSecret, *m_leave;
    ComboBox* m_protocol;
    Column* m_fields;
    Label *m_hint, *m_status;
    IconButton *m_test, *m_save, *m_remove = nullptr;
    std::unique_ptr<ConfirmDialog> m_confirm;
    bool m_hostsTouched = false;
};

class AccountDialog
{
public:
    AccountDialog(Window* parent, AppController& controller, std::optional<mailcore::Account> existing,
                  std::function<void()> onClosed = {})
        : m_dialog(parent, existing ? tr("Edit Account") : tr("Add Account"), 520)
    {
        m_dialog.setHeight(600); // cabe en pantallas de 720 px; lo que sobra se desplaza
        auto* form = m_dialog.setContent<AccountForm>(controller, std::move(existing));
        form->onDone = [this] { m_dialog.close(); };
        m_dialog.onClosed = std::move(onClosed);
    }

    void show() { m_dialog.show(); }

private:
    DialogWindow m_dialog;
};

} // namespace mail
