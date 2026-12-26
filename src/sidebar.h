// Barra lateral estilo Mail de macOS: secciones con encabezado pequeno (Favorites y una por cuenta),
// iconos con el color de acento, fila seleccionada con fondo suave y contador de no leidos a la derecha.
#pragma once

#include <memory>
#include <utility>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app_controller.h"
#include "panes.h"
#include "tr.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/list_view.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

constexpr double kSidebarRowHeight = 30;

class SidebarRowView : public View
{
public:
    std::function<void()> onClicked;

    SidebarRowView()
        : m_icon(addChild<Icon>("mail-folder", 16))
        , m_title(addChild<Label>())
        , m_badge(addChild<Label>())
    {
        m_title->setVerticallyCentered(true);
        m_badge->setVerticallyCentered(true);
        m_badge->setTextAlignment(Label::TextAlignment::Right);
        m_badge->setFontSize(12);
    }

    void bind(const SidebarEntry& entry)
    {
        m_header = entry.kind == SidebarEntry::Kind::Header;
        m_selected = entry.selected && !m_header;
        const Theme& theme = Theme::current();
        m_icon->setVisible(!m_header);
        m_badge->setVisible(!m_header);
        m_title->setText(entry.title);
        if (m_header) {
            m_title->setFontSize(11.5);
            m_title->setWeight(600);
            m_title->setColor(theme.disabledText);
        } else {
            m_title->setFontSize(13.5);
            m_title->setWeight(m_selected ? 600 : 400);
            m_title->setColor(theme.text);
            m_icon->setIconName(entry.icon);
            m_icon->setColor(std::optional<Color>(theme.highlight)); // los iconos de la barra llevan el color de acento
            m_badge->setText(entry.badge > 0 ? std::to_string(entry.badge) : std::string());
            m_badge->setColor(theme.disabledText);
        }
        requestPaint();
    }

    bool acceptsPointer() const override { return !m_header; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double h = geometry().height;
        if (m_header) {
            m_title->setGeometry({18, 8, w - 36, h - 8}); // el texto queda abajo: deja aire sobre la seccion
            return;
        }
        m_icon->setGeometry({18, (h - 16) / 2, 16, 16});
        m_title->setGeometry({44, 0, w - 44 - 52, h});
        m_badge->setGeometry({w - 52, 0, 38, h});
    }

    void paint(Painter& painter) override
    {
        if (m_selected)
            painter.fillRoundedRect(localRect().adjusted(8, 1, -8, -1), 8, Theme::current().text.withAlpha(0.11));
    }

    void pointerRelease(const PointerEvent& event) override
    {
        // Copia local: la accion recarga la lista, que reasigna onClicked de esta misma fila y
        // destruiria el closure que se esta ejecutando.
        if (event.button == MouseButton::Left && localRect().contains(event.position)) {
            const auto action = onClicked;
            if (action)
                action();
        }
    }

private:
    Icon* m_icon;
    Label* m_title;
    Label* m_badge;
    bool m_header = false;
    bool m_selected = false;
};

class Sidebar : public Column
{
public:
    explicit Sidebar(AppController& controller)
        : m_controller(controller)
    {
        setMargins({0, 2, 0, 8});

        m_list = addChild<ListView>();
        m_list->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_list->setRowHeight(kSidebarRowHeight);
        m_list->createItem = [] { return std::make_unique<SidebarRowView>(); };
        m_list->bindItem = [this](View* item, size_t row) {
            auto* view = static_cast<SidebarRowView*>(item);
            const SidebarEntry& entry = m_entries[row];
            view->bind(entry);
            if (entry.kind == SidebarEntry::Kind::Header) {
                view->onClicked = nullptr;
                return;
            }
            view->onClicked = [this, kind = entry.view, account = entry.account, folder = entry.folder] {
                // valores locales: el controlador recarga la lista y destruye este closure durante la llamada
                std::string a = account, f = folder;
                if (kind == MailboxView::Folder)
                    m_controller.selectFolder(std::move(a), std::move(f));
                else
                    m_controller.selectView(kind);
            };
        };
    }

    void update()
    {
        m_entries = m_controller.sidebarEntries();
        m_list->setRowCount(m_entries.size());
        m_list->reload();
    }

private:
    AppController& m_controller;
    ListView* m_list;
    std::vector<SidebarEntry> m_entries;
};

// Columna de la barra lateral: sin fondo propio cuando el compositor desenfoca (se ve el escritorio
// desenfocado, como en macOS); con un fondo gris opaco si no hay desenfoque disponible.
class SidebarPane : public Column
{
protected:
    void paint(Painter& painter) override
    {
        const bool blurred = window() && window()->backgroundGlassAvailable();
        painter.fillRoundedRect(localRect(), 0,
                                blurred ? themeColor(ColorId::SecondBackground).withAlpha(0.45)
                                        : themeColor(ColorId::SecondBackground));
    }
};

} // namespace mail
