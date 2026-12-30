// Barra lateral estilo Mail de macOS: secciones con encabezado pequeno (Favorites y una por cuenta),
// iconos con el color de acento, fila seleccionada con fondo suave y contador de no leidos a la derecha.
#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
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
    std::function<void()> onToggleExpanded; // solo lo usa el encabezado de una cuenta

    SidebarRowView()
        : m_icon(addChild<Icon>("mail-folder", 16))
        , m_title(addChild<Label>())
        , m_badge(addChild<Label>())
        , m_expander(addChild<Label>())
    {
        m_title->setVerticallyCentered(true);
        m_badge->setVerticallyCentered(true);
        m_badge->setTextAlignment(Label::TextAlignment::Right);
        m_badge->setFontSize(12);

        m_expander->setFontSize(10);
        m_expander->setText("+");
        m_expander->setVerticallyCentered(true);
        m_expander->setVisible(false);
    }

    void setExpanded(bool expanded)
    {
        m_expanded = expanded;
        m_expander->setText(expanded ? "-" : "+");
        requestPaint();
    }

    void bind(const SidebarEntry& entry)
    {
        m_header = entry.kind == SidebarEntry::Kind::Header;
        // El expander solo aplica al encabezado de una cuenta:
        // no a "Favorites" (account vacio) ni a las carpetas (folder no vacio).
        m_account = m_header && !entry.account.empty() && entry.folder.empty();
        m_selected = entry.selected && !m_header;
        const Theme& theme = Theme::current();

        m_icon->setVisible(!m_header);
        m_badge->setVisible(!m_header);
        m_title->setText(entry.title);
        m_expander->setVisible(m_account);
        if (m_account)
            m_expander->setColor(theme.disabledText);

        if (m_header) {
            m_title->setFontSize(11.5);
            m_title->setWeight(600);
            m_title->setColor(theme.disabledText);
        } else {
            m_title->setFontSize(13.5);
            m_title->setWeight(400);
            m_title->setColor(m_selected ? theme.highlight : theme.text);
            m_icon->setIconName(entry.icon);
            m_icon->setColor(std::optional<Color>(theme.highlight));
            m_badge->setText(entry.badge > 0 ? std::to_string(entry.badge) : std::string());
            m_badge->setColor(theme.disabledText);
        }
        
        // La geometría depende de si la fila es cabecera de cuenta; el ListView puede reutilizar
        // la fila sin cambiarle el tamaño, así que aplicamos el layout a mano.
        layout();
        requestPaint();
    }

    // Los encabezados de cuenta tambien reciben clics (para el triangulito).
    bool acceptsPointer() const override { return !m_header || m_account; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double h = geometry().height;
        if (m_header) {
            if (m_account) {
                m_expander->setGeometry({4, 8, 14, h - 8});
                m_title->setGeometry({20, 8, w - 38, h - 8});
            } else {
                m_title->setGeometry({18, 8, w - 36, h - 8});
            }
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
        if (event.button != MouseButton::Left || !localRect().contains(event.position))
            return;

        if (m_account) {
            if (m_expander->geometry().contains(event.position)) {
                const auto action = onToggleExpanded;
                if (action)
                    action();
            }
            return;
        }
        if (m_header)
            return;

        // Copia local: la accion recarga la lista, que reasigna onClicked de esta misma fila y
        // destruiria el closure que se esta ejecutando.
        const auto action = onClicked;
        if (action)
            action();
    }

private:
    Icon* m_icon;
    Label* m_title;
    Label* m_badge;
    Label* m_expander;
    bool m_header = false;
    bool m_account = false;
    bool m_selected = false;
    bool m_expanded = true;
};

// src/sidebar.h — reemplaza la clase Sidebar completa (deja el resto del archivo igual)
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
            view->onClicked = nullptr;
            view->onToggleExpanded = nullptr;

            if (entry.kind == SidebarEntry::Kind::Header) {
                // Encabezado de cuenta: triangulito para mostrar/ocultar sus carpetas.
                if (!entry.account.empty() && entry.folder.empty()) {
                    std::string account = entry.account;
                    // m_expanded vacio => cuenta contraida ("+")
                    view->setExpanded(m_expanded.count(account) > 0);
                    view->onToggleExpanded = [this, account] {
                        if (!m_expanded.erase(account))
                            m_expanded.insert(account);
                        update();
                    };
                }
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

        // Igual que en MessageListPanel: los Label tienen el color estampado por bind();
        // al cambiar el tema hay que volver a enlazarlos (reload) para que tomen los
        // colores nuevos al instante y no queden con el color del tema anterior.
        m_themeSub = Theme::changed().connect([this] { update(); });
    }

    void update()
    {
        m_entries = m_controller.sidebarEntries();

        // Si la cabecera de cuenta no trae id, lo tomamos de la primera carpeta que le sigue.
        for (size_t i = 0; i < m_entries.size(); ++i) {
            SidebarEntry& entry = m_entries[i];
            if (entry.kind != SidebarEntry::Kind::Header || !entry.account.empty())
                continue;
            for (size_t j = i + 1; j < m_entries.size(); ++j) {
                if (m_entries[j].kind == SidebarEntry::Kind::Header)
                    break;
                if (!m_entries[j].account.empty()) {
                    entry.account = m_entries[j].account;
                    break;
                }
            }
        }

        // Oculta las carpetas de las cuentas que no esten desplegadas.
        // Las filas de vista (All Inboxes, Flagged...) tienen account vacio y nunca se ocultan.
        m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(),
            [this](const SidebarEntry& entry) {
                if (entry.kind == SidebarEntry::Kind::Header || entry.account.empty())
                    return false;
                return m_expanded.count(entry.account) == 0;
            }), m_entries.end());

        m_list->setRowCount(m_entries.size());
        m_list->reload();
    }

private:
    AppController& m_controller;
    ListView* m_list;
    std::vector<SidebarEntry> m_entries;
    std::set<std::string> m_expanded; // ids de cuentas desplegadas; vacio = todas contraidas
    base::Subscription m_themeSub;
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