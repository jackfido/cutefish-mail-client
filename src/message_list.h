// Columna central estilo Mail de macOS: encabezado con titulo y conteo, y filas de cuatro lineas
// (remitente + origen + fecha, asunto, vista previa de dos lineas). Menu contextual con clic derecho.
#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <string>

#include "actions.h"
#include "app_controller.h"
#include "icon_button.h"
#include "panes.h"
#include "tr.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/list_view.h"
#include "ui/menu.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "base/signal.h"   // base::Subscription, para Theme::changed()
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

constexpr double kMessageRowHeight = 92;

class MessageRowView : public View
{
public:
    std::function<void(uint32_t modifiers)> onClicked;
    std::function<void(PointF windowPosition)> onContextMenu;

    MessageRowView()
        : m_from(addChild<Label>())
        , m_origin(addChild<Label>())
        , m_date(addChild<Label>())
        , m_subject(addChild<Label>())
        , m_preview(addChild<Label>())
        , m_flag(addChild<Icon>("mail-flag-fill", 13))
        , m_clip(addChild<Icon>("mail-attach", 13))
    {
        m_from->setFontSize(14);
        m_origin->setFontSize(12);
        m_origin->setTextAlignment(Label::TextAlignment::Right);
        m_date->setTextAlignment(Label::TextAlignment::Right);
        m_date->setFontSize(12);
        m_subject->setFontSize(13);
        m_preview->setFontSize(12);
        m_preview->setWrap(true);
        m_preview->setMaximumLineCount(2);
    }

    void bind(const mailcore::MessageRow& message, bool selected, bool showRecipient, const std::string& origin)
    {
        m_selected = selected;
        m_unread = message.unread();
        m_hasOrigin = !origin.empty();

        std::string who;
        if (showRecipient) {
            const auto to = mailcore::parseAddressList(message.toList);
            who = to.empty() ? tr("(no recipient)") : tr("To: %1", {to.front().display()});
        } else {
            who = message.fromName.empty() ? message.fromEmail : message.fromName;
        }
        m_from->setText(who);
        m_origin->setText(origin);
        m_date->setText(formatDate(message.date, false));
        m_subject->setText(message.subject.empty() ? tr("(no subject)") : message.subject);
        m_preview->setText(message.preview);
        m_flag->setVisible(message.flagged());
        m_clip->setVisible(message.hasAttachments);

        const Theme& theme = Theme::current();
        const Color main = selected ? theme.highlightedText : theme.text;
        const Color dim = selected ? theme.highlightedText.withAlpha(0.85) : theme.disabledText;
        m_from->setColor(main);
        m_from->setWeight(m_unread ? 700 : 600);
        m_subject->setColor(main);
        m_subject->setWeight(m_unread ? 600 : 500);
        m_origin->setColor(dim);
        m_date->setColor(dim);
        m_preview->setColor(dim);
        m_flag->setColor(selected ? theme.highlightedText : Color::rgb(0xFF9500)); // naranja, como en macOS
        m_clip->setColor(dim);
        requestPaint();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double dateWidth = 62;
        const double originWidth = m_hasOrigin ? std::min(150.0, (w - 40) * 0.42) : 0;
        const double right = w - 16;
        m_date->setGeometry({right - dateWidth, 9, dateWidth, 20});
        m_origin->setGeometry({right - dateWidth - 6 - originWidth, 9, originWidth, 20});
        m_from->setGeometry({24, 9, std::max(20.0, right - dateWidth - 6 - originWidth - 6 - 24), 20});
        // los iconos de bandera y adjunto comparten la linea del asunto, a la derecha
        double iconsRight = right;
        if (m_clip->isVisible()) {
            iconsRight -= 15;
            m_clip->setGeometry({iconsRight, 33, 13, 13});
            iconsRight -= 4;
        }
        if (m_flag->isVisible()) {
            iconsRight -= 15;
            m_flag->setGeometry({iconsRight, 33, 13, 13});
            iconsRight -= 4;
        }
        m_subject->setGeometry({24, 30, std::max(20.0, iconsRight - 24), 20});
        m_preview->setGeometry({24, 50, w - 24 - 16, 34});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        if (m_selected)
            painter.fillRoundedRect(localRect().adjusted(6, 2, -6, -2), 10, theme.highlight);
        else
            painter.fillRoundedRect({24, geometry().height - 1, geometry().width - 24 - 8, 1}, 0, hairlineColor());
        if (m_unread) // punto azul de "no leido" a la izquierda
            painter.fillEllipse({9, 15, 8, 8}, m_selected ? theme.highlightedText : theme.highlight);
    }

    void pointerPress(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Right) {
            const auto menu = onContextMenu;
            const PointF at = mapToWindow(event.position);
            if (menu)
                menu(at);
        }
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button == MouseButton::Left && localRect().contains(event.position)) {
            const auto action = onClicked;
            if (action)
                action(event.modifiers);  // <--- envía el bitmask completo
        }
    }

private:
    Label* m_from;
    Label* m_origin;
    Label* m_date;
    Label* m_subject;
    Label* m_preview;
    Icon* m_flag;
    Icon* m_clip;
    bool m_selected = false;
    bool m_unread = false;
    bool m_hasOrigin = false;
};

class MessageListPanel : public Pane
{
public:
    MessageListPanel(AppController& controller, Actions& actions)
        : m_controller(controller)
        , m_actions(actions)
    {
        auto* band = addChild<Band>();
        band->setMargins({18, 0, 10, 0});
        auto* titles = band->addChild<Column>();
        titles->setLayoutHints({.fillWidth = true});
        m_title = titles->addChild<Label>();
        m_title->setFontSize(16);
        m_title->setWeight(700);
        m_subtitle = titles->addChild<Label>();
        m_subtitle->setFontSize(12);
        m_subtitle->setColor(Theme::current().disabledText);
        m_refresh = band->addChild<IconButton>("mail-refresh");
        m_refresh->setToolTip(tr("Refresh"));
        m_refresh->onClicked = [this] { call(m_actions.refresh); };

        m_list = addChild<ListView>();
        m_list->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_list->setRowHeight(kMessageRowHeight);
        m_list->createItem = [] { return std::make_unique<MessageRowView>(); };
        m_list->bindItem = [this](View* item, size_t row) {
            auto* view = static_cast<MessageRowView*>(item);
            const mailcore::MessageRow& message = m_controller.messages()[row];
            const std::string origin = m_controller.showsOrigin()
                                           ? m_controller.folderLabel(message) + " \u2013 " + m_controller.accountLabel(message.account)
                                           : std::string();
            view->bind(message, m_controller.isMessageSelected(message.id), m_controller.showsRecipients(), origin);
            view->onClicked = [this, id = message.id](uint32_t mods) {
                const bool ctrl  = (mods & 0x00000002) != 0; // Control
                const bool shift = (mods & 0x00000001) != 0; // Shift
                if (ctrl) {
                    m_controller.selectMessage(id, true, false);
                } else if (shift) {
                    m_controller.selectMessage(id, false, true);
                } else {
                    // clic simple: abre el lector y descarga el cuerpo
                    m_controller.openMessage(id);
                }
                m_list->reload();
                refreshHeader();
            };
            view->onContextMenu = [this, id = message.id](PointF at) {
                if (!m_controller.isMessageSelected(id)) {
                    m_controller.selectMessage(id, false, false);
                    m_list->reload();
                    refreshHeader();
                }
                showContextMenu(at);
            };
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

        // Los Label tienen el color estampado por bind(); al cambiar el tema hay que
        // volver a enlazarlos para que tomen los colores nuevos (si no, tardan hasta
        // el siguiente reload).
        m_themeSub = Theme::changed().connect([this] { update(); });
    }

    void update()
    {
        refreshHeader();
        m_empty->setColor(Theme::current().disabledText);
        m_list->setRowCount(m_controller.messages().size());
        m_list->reload();
        m_empty->setVisible(m_controller.messages().empty());
    }

    // Solo refresca el resaltado (cambio de seleccion).
    void refreshSelection() { m_list->reload(); }

    void setBusy(bool busy)
    {
        m_busy = busy;
        refreshHeader();
    }

private:
    static void call(const std::function<void()>& action)
    {
        if (action)
            action();
    }

    void refreshHeader()
    {
        m_title->setText(m_controller.selectionTitle());
        m_subtitle->setColor(Theme::current().disabledText);
        m_subtitle->setText(m_busy ? tr("Syncing…") : m_controller.selectionSubtitle());
    }

    void showContextMenu(PointF windowPosition)
    {
        if (Window* w = window())
            m_menu->popup(w, windowPosition);
    }

    AppController& m_controller;
    Actions& m_actions;
    Label* m_title;
    Label* m_subtitle;
    IconButton* m_refresh;
    ListView* m_list;
    Label* m_empty;
    std::unique_ptr<Menu> m_menu;
    bool m_busy = false;
    base::Subscription m_themeSub;
};

} // namespace mail
