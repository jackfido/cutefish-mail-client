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
#include "core/log.h"
#include "form_helpers.h"
#include "ui/button.h"
#include "ui/check_box.h"
#include "ui/combo_box.h"
#include "ui/dialog_window.h"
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
        setMargins({20, 8, 20, 16});
        setSpacing(8);

        m_name = addTextField(this, "Nombre");
        m_email = addTextField(this, "Correo");
        m_password = addTextField(this, "Contraseña", 120, true);
        m_hint = addChild<Label>();
        m_hint->setFontSize(12);
        m_hint->setWrap(true);
        m_hint->setColor(Theme::current().disabledText);
        m_hint->setLayoutHints({.fillWidth = true});
        m_hint->setVisible(false);

        addSection("Servidor de entrada");
        auto* protocolRow = addFormRow(this, "Protocolo");
        m_protocol = protocolRow->addChild<ComboBox>(std::vector<std::string>{"IMAP", "POP3"});
        m_protocol->setLayoutHints({.fillWidth = true});
        m_protocol->onActivated = [this](int) { protocolChanged(); };
        m_imapHost = addTextField(this, "Servidor");
        auto* imapRow = addFormRow(this, "Puerto / seguridad");
        m_imapPort = imapRow->addChild<TextField>();
        m_imapPort->setLayoutHints({.preferredWidth = 80});
        m_imapSecurity = imapRow->addChild<ComboBox>(securityItems());
        m_imapSecurity->setLayoutHints({.fillWidth = true});

        addSection("Servidor de salida (SMTP)");
        m_smtpHost = addTextField(this, "Servidor");
        auto* smtpRow = addFormRow(this, "Puerto / seguridad");
        m_smtpPort = smtpRow->addChild<TextField>();
        m_smtpPort->setLayoutHints({.preferredWidth = 80});
        m_smtpSecurity = smtpRow->addChild<ComboBox>(securityItems());
        m_smtpSecurity->setLayoutHints({.fillWidth = true});

        addSection("Avanzado");
        m_username = addTextField(this, "Usuario");
        m_username->setPlaceholder("(igual que el correo)");
        auto* sigRow = addFormRow(this, "Firma");
        m_signature = sigRow->addChild<TextArea>();
        m_signature->setLayoutHints({.fillWidth = true, .preferredHeight = 64});
        m_leave = addChild<CheckBox>("Dejar una copia de los mensajes en el servidor (POP3)");
        m_leave->setChecked(true);
        m_leave->setVisible(false);
        m_fileSecret = addChild<CheckBox>("Guardar la contraseña en un archivo local, sin cifrar (solo permisos del usuario)");
        m_fileSecret->setVisible(false); // solo aparece si el llavero del sistema falla
        m_insecure = addChild<CheckBox>("Aceptar certificados no verificados (servidores propios)");
        m_plain = addChild<CheckBox>("Permitir contraseña sin cifrar (solo pruebas locales)");

        m_status = addChild<Label>();
        m_status->setWrap(true);
        m_status->setFontSize(12);
        m_status->setLayoutHints({.fillWidth = true});
        m_status->setVisible(false);

        auto* buttons = addChild<Row>();
        buttons->setSpacing(8);
        buttons->setLayoutHints({.fillWidth = true});
        if (m_existing) {
            m_remove = buttons->addChild<Button>("Eliminar cuenta");
            m_remove->onClicked = [this] { confirmRemove(); };
        }
        buttons->addStretch();
        m_test = buttons->addChild<Button>("Probar conexión");
        m_test->onClicked = [this] { test(); };
        auto* cancel = buttons->addChild<Button>("Cancelar");
        cancel->onClicked = [this] { finish(); };
        m_save = buttons->addChild<Button>("Guardar");
        m_save->onClicked = [this] { save(); };

        load();

        m_email->onEditingFinished = [this] { applyPreset(); };
        // Puertos estandar: la seguridad habitual se ajusta sola (se puede cambiar despues)
        m_imapPort->onEditingFinished = [this] {
            const std::string p = trimmed(m_imapPort->text());
            if (p == "993" || p == "995") m_imapSecurity->setCurrentIndex(0);
            else if (p == "143" || p == "110") m_imapSecurity->setCurrentIndex(1);
            if (!isPop() && (p == "995" || p == "110"))
                setStatus("El puerto " + p + " es de POP3: cambia el protocolo a POP3 o usa 993 (SSL/TLS) / 143 (STARTTLS).", true);
            else if (isPop() && (p == "993" || p == "143"))
                setStatus("El puerto " + p + " es de IMAP: cambia el protocolo a IMAP o usa 995 (SSL/TLS) / 110 (STARTTLS).", true);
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
    static std::vector<std::string> securityItems() { return {"SSL/TLS", "STARTTLS", "Ninguna"}; }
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
        auto* label = addChild<Label>(title);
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
        m_password->setPlaceholder("(sin cambios)");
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
        m_hint->setText("Este proveedor exige una contraseña de aplicación (no tu contraseña normal), "
                        "creada en la configuración de seguridad de tu cuenta. El inicio de sesión OAuth2 "
                        "todavía no está soportado.");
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
                error = std::string("Puerto ") + what + " no válido";
                return false;
            }
        };
        if (a.email.find('@') == std::string::npos) {
            error = "Escribe un correo válido";
            return std::nullopt;
        }
        if (a.imapHost.empty() || a.smtpHost.empty()) {
            error = "Indica los servidores IMAP y SMTP";
            return std::nullopt;
        }
        if (!port(trimmed(m_imapPort->text()), "IMAP", a.imapPort) || !port(trimmed(m_smtpPort->text()), "SMTP", a.smtpPort))
            return std::nullopt;
        if (!isPop() && (a.imapPort == 995 || a.imapPort == 110)) {
            error = "El puerto " + std::to_string(a.imapPort) + " es de POP3. Cambia el protocolo a POP3, o usa IMAP: 993 (SSL/TLS) o 143 (STARTTLS).";
            return std::nullopt;
        }
        if (isPop() && (a.imapPort == 993 || a.imapPort == 143)) {
            error = "El puerto " + std::to_string(a.imapPort) + " es de IMAP. Cambia el protocolo a IMAP, o usa POP3: 995 (SSL/TLS) o 110 (STARTTLS).";
            return std::nullopt;
        }
        if (a.smtpPort == 993 || a.smtpPort == 143 || a.smtpPort == 995 || a.smtpPort == 110) {
            error = "El puerto " + std::to_string(a.smtpPort) + " es de recepcion. Para enviar usa 465 (SSL/TLS) o 587 (STARTTLS).";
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
            setStatus("Escribe la contraseña", true);
            return;
        }
        std::string password = m_password->text();
        if (password.empty() && m_existing) {
            setStatus("Escribe la contraseña para probar la conexión", true);
            return;
        }
        setBusy(true);
        setStatus("Probando conexión…", false);
        m_controller.testAccount(*account, password, [this](bool ok, const std::string& message) {
            setBusy(false);
            setStatus(ok ? "Conexión correcta (IMAP y SMTP)"
                         : message + "\n\nDetalles técnicos en: " + mailcore::logFilePath(),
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
            setStatus("Escribe la contraseña", true);
            return;
        }
        const bool allowFile = m_fileSecret->isChecked();
        const bool ok = m_existing ? m_controller.updateAccount(*account, m_password->text(), allowFile, error)
                                   : !m_controller.addAccount(*account, m_password->text(), allowFile, error).empty();
        if (!ok) {
            if (error.rfind("KEYRING:", 0) == 0) {
                error = error.substr(8);
                m_fileSecret->setVisible(true); // pedir permiso explicito para el archivo local
            }
            setStatus(error + "\n\nDetalles técnicos en: " + mailcore::logFilePath(), true);
            return;
        }
        finish();
    }

    void confirmRemove()
    {
        m_confirm = std::make_unique<ConfirmDialog>(window(), "¿Eliminar cuenta?",
                                                    "Se borrarán la cuenta, su contraseña guardada y el correo "
                                                    "en caché. Los mensajes del servidor no se tocan.");
        m_confirm->setConfirmText("Eliminar");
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
    Label *m_hint, *m_status;
    Button *m_test, *m_save, *m_remove = nullptr;
    std::unique_ptr<ConfirmDialog> m_confirm;
    bool m_hostsTouched = false;
};

class AccountDialog
{
public:
    AccountDialog(Window* parent, AppController& controller, std::optional<mailcore::Account> existing,
                  std::function<void()> onClosed = {})
        : m_dialog(parent, existing ? "Editar cuenta" : "Añadir cuenta", 520)
    {
        m_dialog.setHeight(existing ? 700 : 690);
        auto* form = m_dialog.setContent<AccountForm>(controller, std::move(existing));
        form->onDone = [this] { m_dialog.close(); };
        m_dialog.onClosed = std::move(onClosed);
    }

    void show() { m_dialog.show(); }

private:
    DialogWindow m_dialog;
};

} // namespace mail
