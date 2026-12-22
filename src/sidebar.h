// Panel izquierdo: selector de cuenta y lista de carpetas.
#pragma once

#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app_controller.h"
#include "tr.h"
#include "ui/combo_box.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/list_view.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

inline const char* folderIcon(const mailcore::FolderRow& f)
{
    using mailcore::FolderRole;
    switch (f.role) {
    case FolderRole::Inbox: return "mail-inbox";
    case FolderRole::Sent: return "mail-send";
    case FolderRole::Drafts: return "mail-drafts";
    case FolderRole::Trash: return "mail-trash";
    case FolderRole::Junk: return "mail-junk";
    case FolderRole::Archive: return "mail-archive";
    default: return "mail-folder";
    }
}

inline std::string folderTitle(const mailcore::FolderRow& f)
{
    using mailcore::FolderRole;
    switch (f.role) {
    case FolderRole::Inbox: return tr("Inbox");
    case FolderRole::Sent: return tr("Sent");
    case FolderRole::Drafts: return tr("Drafts");
    case FolderRole::Trash: return tr("Trash");
    case FolderRole::Junk: return tr("Junk");
    case FolderRole::Archive: return tr("Archive");
    default: return f.name;
    }
}

class FolderRowView : public View
{
public:
    std::function<void()> onClicked;

    FolderRowView()
        : m_icon(addChild<Icon>("mail-folder", 16))
        , m_name(addChild<Label>())
        , m_count(addChild<Label>())
    {
        m_name->setVerticallyCentered(true);
        m_count->setVerticallyCentered(true);
        m_count->setTextAlignment(Label::TextAlignment::Right);
        m_count->setFontSize(12);
    }

    void bind(const mailcore::FolderRow& folder, bool selected)
    {
        m_selected = selected;
        m_icon->setIconName(folderIcon(folder));
        m_name->setText(folderTitle(folder));
        m_count->setText(folder.unread > 0 ? std::to_string(folder.unread) : std::string());
        const Theme& theme = Theme::current();
        const Color main = selected ? theme.highlightedText : theme.text;
        m_name->setColor(main);
        m_icon->setColor(selected ? std::optional<Color>(theme.highlightedText) : std::nullopt);
        m_count->setColor(selected ? theme.highlightedText : theme.disabledText);
        m_name->setWeight(folder.unread > 0 ? 600 : 400);
        requestPaint();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        m_icon->setGeometry({18, (geometry().height - 16) / 2, 16, 16});
        m_name->setGeometry({42, 0, w - 42 - 56, geometry().height});
        m_count->setGeometry({w - 56, 0, 44, geometry().height});
    }

    void paint(Painter& painter) override
    {
        if (m_selected)
            painter.fillRoundedRect(localRect().adjusted(8, 1, -8, -1), 8, Theme::current().highlight);
    }

    void pointerRelease(const PointerEvent& event) override
    {
        // Copia local: la accion recarga la lista, que reasigna onClicked de esta misma fila
        // y destruiria el closure que se esta ejecutando.
        if (localRect().contains(event.position)) {
            const auto action = onClicked;
            if (action)
                action();
        }
    }

private:
    Icon* m_icon;
    Label* m_name;
    Label* m_count;
    bool m_selected = false;
};

class Sidebar : public Column
{
public:
    explicit Sidebar(AppController& controller)
        : m_controller(controller)
    {
        setMargins({0, 10, 0, 10});
        setSpacing(6);

        m_accounts = addChild<ComboBox>();
        m_accounts->setLayoutHints({.fillWidth = true, .margins = {10, 0, 10, 0}});
        m_accounts->onActivated = [this](int index) {
            if (index >= 0 && size_t(index) < m_accountIds.size())
                m_controller.selectAccount(m_accountIds[size_t(index)]);
        };

        m_list = addChild<ListView>();
        m_list->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_list->setRowHeight(32);
        m_list->createItem = [this] {
            auto row = std::make_unique<FolderRowView>();
            return row;
        };
        m_list->bindItem = [this](View* item, size_t row) {
            auto* view = static_cast<FolderRowView*>(item);
            const mailcore::FolderRow& folder = m_rows[row];
            view->bind(folder, folder.path == m_controller.currentFolder());
            view->onClicked = [this, path = folder.path] { m_controller.selectFolder(path); };
        };
    }

    // Vuelve a leer cuentas y carpetas del controlador.
    void update()
    {
        const std::vector<mailcore::Account> accounts = m_controller.accounts();
        m_accountIds.clear();
        std::vector<std::string> titles;
        int current = 0;
        for (size_t i = 0; i < accounts.size(); ++i) {
            m_accountIds.push_back(accounts[i].id);
            titles.push_back(accounts[i].email);
            if (accounts[i].id == m_controller.currentAccount())
                current = int(i);
        }
        m_accounts->setItems(titles);
        m_accounts->setCurrentIndex(current);
        m_accounts->setVisible(accounts.size() > 1);

        m_rows = m_controller.folders();
        m_list->setRowCount(m_rows.size());
        m_list->reload();
    }

private:
    AppController& m_controller;
    ComboBox* m_accounts;
    ListView* m_list;
    std::vector<std::string> m_accountIds;
    std::vector<mailcore::FolderRow> m_rows;
};

} // namespace mail
