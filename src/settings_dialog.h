// Ajustes de la aplicacion: por ahora, el idioma de la interfaz.
#pragma once

#include <utility>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/i18n.h"
#include "form_helpers.h"
#include "icon_button.h"
#include "tr.h"
#include "ui/button.h"
#include "ui/combo_box.h"
#include "ui/dialog_window.h"
#include "ui/icon.h"

namespace mail {

using namespace cutefish::ui;

class SettingsForm : public Column
{
public:
    std::function<void()> onDone;
    // El idioma elegido ya se guardo en disco; se aplica al reiniciar.
    std::function<void()> onLanguageChanged;

    SettingsForm()
        : m_languages(mailcore::i18n::available())
    {
        setMargins({20, 8, 20, 16});
        setSpacing(10);

        std::vector<std::string> names;
        int current = 0;
        for (size_t i = 0; i < m_languages.size(); ++i) {
            names.push_back(mailcore::i18n::nativeName(m_languages[i])); // cada idioma con su propio nombre
            if (m_languages[i] == mailcore::i18n::language())
                current = int(i);
        }
        auto* row = addFormRow(this, tr("Language"), 100);
        row->addChild<Icon>("mail-globe", 16);
        m_language = row->addChild<ComboBox>(names);
        m_language->setCurrentIndex(current);
        m_language->setLayoutHints({.fillWidth = true});

        // Frequency setting
        auto* freqRow = addFormRow(this, tr("Check frequency"), 100);
        freqRow->addChild<Icon>("mail-refresh", 16);
        std::vector<std::string> freqOptions = {"Every minute", "Every 15 minutes", "Every 30 minutes", "Every hour", "Every 6 hours", "Every 24 hours"};
        m_frequency = freqRow->addChild<ComboBox>(freqOptions);
        // Set current frequency - default to every 15 minutes
        int freqCurrent = 1; // Default to every 15 minutes
        m_frequency->setCurrentIndex(freqCurrent);
        m_frequency->setLayoutHints({.fillWidth = true});

        auto* note = addChild<Label>(tr("The new language is applied when Mail restarts."));
        note->setFontSize(12);
        note->setWrap(true);
        note->setColor(Theme::current().disabledText);
        note->setLayoutHints({.fillWidth = true});

        m_status = addChild<Label>();
        m_status->setFontSize(12);
        m_status->setWrap(true);
        m_status->setColor(Color::rgb(0xD73A32));
        m_status->setLayoutHints({.fillWidth = true});
        m_status->setVisible(false);

        auto* buttons = addChild<Row>();
        buttons->setSpacing(8);
        buttons->setLayoutHints({.fillWidth = true});
        buttons->addStretch();
        auto* cancel = buttons->addChild<IconButton>("mail-close", tr("Cancel"));
        cancel->onClicked = [this] { finish(); };
        auto* save = buttons->addChild<IconButton>("mail-save", tr("Save"));
        save->onClicked = [this] { save_(); };
    }

private:
    void save_()
    {
        const int index = m_language->currentIndex();
        if (index < 0 || size_t(index) >= m_languages.size()) {
            finish();
            return;
        }
        const mailcore::Language chosen = m_languages[size_t(index)];
        if (chosen == mailcore::i18n::language()) { // nada que cambiar
            finish();
            return;
        }
        std::string error;
        if (!mailcore::i18n::saveLanguage(chosen, error)) {
            m_status->setText(error);
            m_status->setVisible(true);
            return;
        }
        const auto changed = onLanguageChanged; // copia: finish() cierra el dialogo que contiene este callback
        finish();
        if (changed)
            changed();
    }

    void finish()
    {
        if (onDone)
            onDone();
    }

    std::vector<mailcore::Language> m_languages;
    ComboBox* m_language;
    Label* m_status;
    ComboBox* m_frequency;
};

class SettingsDialog
{
public:
    SettingsDialog(Window* parent, std::function<void()> onLanguageChanged)
        : m_dialog(parent, tr("Settings"), 440)
    {
        m_dialog.setHeight(210);
        auto* form = m_dialog.setContent<SettingsForm>();
        form->onDone = [this] { m_dialog.close(); };
        form->onLanguageChanged = std::move(onLanguageChanged);
    }

    void show() { m_dialog.show(); }

private:
    DialogWindow m_dialog;
};

} // namespace mail
