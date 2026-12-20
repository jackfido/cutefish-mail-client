// Panel izquierdo: lista de buzones.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/label.h"
#include "ui/layout.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

class SidebarRow : public View
{
public:
    std::function<void()> onClicked;

    explicit SidebarRow(std::string text)
        : m_label(addChild<Label>(std::move(text)))
    {
        m_label->setVerticallyCentered(true);
        setLayoutHints({.fillWidth = true, .preferredHeight = 32});
    }

    void setSelected(bool selected)
    {
        m_selected = selected;
        const Theme& theme = Theme::current();
        m_label->setColor(selected ? theme.highlightedText : theme.text);
        requestPaint();
    }

    void setCount(int unread)
    {
        m_label->setText(m_title + (unread > 0 ? "  (" + std::to_string(unread) + ")" : ""));
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override { m_label->setGeometry(localRect().adjusted(16, 0, -12, 0)); }

    void paint(Painter& painter) override
    {
        if (m_selected)
            painter.fillRoundedRect(localRect().adjusted(8, 1, -8, -1), 8,
                                    Theme::current().highlight);
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (localRect().contains(event.position) && onClicked)
            onClicked();
    }

private:
    Label* m_label;
    std::string m_title = m_label->text();
    bool m_selected = false;
};

class Sidebar : public Column
{
public:
    std::function<void(size_t)> onMailboxSelected;

    Sidebar()
    {
        setMargins({0, 12, 0, 12});
        setSpacing(2);
    }

    void setMailboxes(const std::vector<std::string>& names)
    {
        for (size_t i = 0; i < names.size(); ++i) {
            auto* row = addChild<SidebarRow>(names[i]);
            row->onClicked = [this, i] { select(i); };
            m_rows.push_back(row);
        }
        if (!m_rows.empty())
            select(0);
    }

    void select(size_t index)
    {
        for (size_t i = 0; i < m_rows.size(); ++i)
            m_rows[i]->setSelected(i == index);
        if (onMailboxSelected)
            onMailboxSelected(index);
    }

private:
    std::vector<SidebarRow*> m_rows;
};

} // namespace mail
