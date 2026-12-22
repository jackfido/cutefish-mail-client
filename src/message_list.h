// Panel central: busqueda, lista de mensajes y menu contextual.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "actions.h"
#include "tr.h"
#include "app_controller.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/list_view.h"
#include "ui/menu.h"
#include "ui/painter.h"
#include "ui/search_field.h"
#include "ui/theme.h"
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

class MessageRowView : public View
{
public:
    std::function<void()> onClicked;
    std::function<void(PointF windowPosition)> onContextMenu;

    MessageRowView()
        : m_from(addChild<Label>())
        , m_date(addChild<Label>())
        , m_subject(addChild<Label>())
        , m_flag(addChild<Icon>("mail-flag-fill", 14))
        , m_clip(addChild<Icon>("mail-attach", 14))
    {
        m_date->setTextAlignment(Label::TextAlignment::Right);
        m_date->setFontSize(12);
    }

    void bind(const mailcore::MessageRow& message, bool selected, bool showRecipient)
    {
        m_selected = selected;
        m_unread = message.unread();

        std::string who;
        if (showRecipient) {
            const auto to = mailcore::parseAddressList(message.toList);
            who = to.empty() ? tr("(no recipient)") : tr("To: %1", {to.front().display()});
        } else {
            who = message.fromName.empty() ? message.fromEmail : message.fromName;
        }
        m_from->setText(who);
        m_date->setText(formatDate(message.date, false));
        m_subject->setText(message.subject.empty() ? tr("(no subject)") : message.subject);
        m_flag->setVisible(message.flagged());
        m_clip->setVisible(message.hasAttachments);

        const Theme& theme = Theme::current();
        const Color main = selected ? theme.highlightedText : theme.text;
        const Color dim = selected ? theme.highlightedText : theme.disabledText;
        m_from->setColor(main);
        m_from->setWeight(m_unread ? 700 : 400);
        m_subject->setColor(dim);
        m_subject->setWeight(m_unread ? 600 : 400);
        m_date->setColor(dim);
        m_flag->setColor(selected ? theme.highlightedText : Color::rgb(0xFF9500)); // naranja, como en macOS
        m_clip->setColor(dim);
        requestPaint();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        m_from->setGeometry({22, 10, w - 22 - 70, 20});
        m_date->setGeometry({w - 62, 10, 50, 20});
        m_subject->setGeometry({22, 32, w - 22 - 58, 20});
        m_clip->setGeometry({w - 54, 35, 14, 14});
        m_flag->setGeometry({w - 34, 35, 14, 14});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        if (m_selected)
            painter.fillRoundedRect(localRect().adjusted(6, 2, -6, -2), 10, theme.highlight);
        if (m_unread)
            painter.fillEllipse({10, 16, 8, 8}, m_selected ? theme.highlightedText : theme.highlight);
    }

    void pointerPress(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Right) {
            const auto select = onClicked; // copias: las acciones recargan la lista y reasignan estos callbacks
            const auto menu = onContextMenu;
            const PointF at = mapToWindow(event.position);
            if (select)
                select();
            if (menu)
                menu(at);
        }
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Left && localRect().contains(event.position)) {
            const auto action = onClicked;
            if (action)
                action();
        }
    }

private:
    Label* m_from;
    Label* m_date;
    Label* m_subject;
    Icon* m_flag;
    Icon* m_clip;
    bool m_selected = false;
    bool m_unread = false;
};

class MessageListPanel : public Column
{
public:
    MessageListPanel(AppController& controller, Actions& actions)
        : m_controller(controller)
        , m_actions(actions)
    {
        setMargins({10, 8, 10, 0});
        setSpacing(8);

        m_search = addChild<SearchField>(tr("Search"));
        m_search->setLayoutHints({.fillWidth = true});
        m_search->onTextChanged = [this] { m_controller.setSearch(m_search->text()); };

        m_list = addChild<ListView>();
        m_list->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_list->setRowHeight(62);
        m_list->createItem = [] { return std::make_unique<MessageRowView>(); };
        m_list->bindItem = [this](View* item, size_t row) {
            auto* view = static_cast<MessageRowView*>(item);
            const mailcore::MessageRow& message = m_controller.messages()[row];
            const auto selected = m_controller.selected();
            view->bind(message, selected && selected->id == message.id, m_showRecipient);
            view->onClicked = [this, id = message.id] { m_controller.openMessage(id); };
            view->onContextMenu = [this](PointF at) { showContextMenu(at); };
        };

        m_empty = addChild<Label>(tr("No messages"));
        m_empty->setColor(Theme::current().disabledText);
        m_empty->setTextAlignment(Label::TextAlignment::Center);
        m_empty->setLayoutHints({.fillWidth = true});

        m_menu = std::make_unique<Menu>();
        m_menu->addItem(tr("Reply"), [this] { call(m_actions.reply); });
        m_menu->addItem(tr("Reply All"), [this] { call(m_actions.replyAll); });
        m_menu->addItem(tr("Forward"), [this] { call(m_actions.forward); });
        m_menu->addSeparator();
        m_menu->addItem(tr("Mark as Read / Unread"), [this] { call(m_actions.toggleRead); });
        m_menu->addItem(tr("Flag / Unflag"), [this] { call(m_actions.toggleFlagged); });
        m_menu->addSeparator();
        m_menu->addItem(tr("Delete"), [this] { call(m_actions.remove); });
    }

    void update()
    {
        m_showRecipient = false;
        for (const mailcore::FolderRow& f : m_controller.folders())
            if (f.path == m_controller.currentFolder())
                m_showRecipient = f.role == mailcore::FolderRole::Sent || f.role == mailcore::FolderRole::Drafts;
        m_list->setRowCount(m_controller.messages().size());
        m_list->reload();
        m_empty->setVisible(m_controller.messages().empty());
    }

    // Solo refresca el resaltado (cambio de seleccion).
    void refreshSelection() { m_list->reload(); }

private:
    static void call(const std::function<void()>& action)
    {
        if (action)
            action();
    }

    void showContextMenu(PointF windowPosition)
    {
        if (Window* w = window())
            m_menu->popup(w, windowPosition);
    }

    AppController& m_controller;
    Actions& m_actions;
    SearchField* m_search;
    ListView* m_list;
    Label* m_empty;
    std::unique_ptr<Menu> m_menu;
    bool m_showRecipient = false;
};

} // namespace mail
