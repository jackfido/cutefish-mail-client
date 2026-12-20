// Panel central: busqueda + lista de mensajes.
#pragma once

#include <algorithm>
#include <cctype>
#include <functional>
#include <string>
#include <vector>

#include "mail_data.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/list_view.h"
#include "ui/painter.h"
#include "ui/search_field.h"
#include "ui/theme.h"
#include "ui/view.h"

namespace mail {

using namespace cutefish::ui;

class MessageRow : public View
{
public:
    std::function<void(size_t row)> onClicked;

    MessageRow()
        : m_from(addChild<Label>())
        , m_date(addChild<Label>())
        , m_subject(addChild<Label>())
        , m_preview(addChild<Label>())
    {
        m_from->setWeight(600);
        m_date->setTextAlignment(Label::TextAlignment::Right);
        m_date->setFontSize(12);
        m_preview->setFontSize(12);
    }

    void bind(const Message& message, size_t row, bool selected)
    {
        m_row = row;
        m_unread = message.unread;
        m_selected = selected;
        m_from->setText(message.from);
        m_date->setText(message.date);
        m_subject->setText(message.subject);
        m_preview->setText(message.preview);

        const Theme& theme = Theme::current();
        const Color main = selected ? theme.highlightedText : theme.text;
        const Color dim = selected ? theme.highlightedText : theme.disabledText;
        m_from->setColor(main);
        m_subject->setColor(main);
        m_date->setColor(dim);
        m_preview->setColor(dim);
        requestPaint();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double dateWidth = 56;
        m_from->setGeometry({22, 8, w - 22 - dateWidth - 20, 20});
        m_date->setGeometry({w - dateWidth - 12, 8, dateWidth, 20});
        m_subject->setGeometry({22, 29, w - 34, 20});
        m_preview->setGeometry({22, 50, w - 34, 18});
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        const RectF card = localRect().adjusted(6, 2, -6, -2);
        if (m_selected)
            painter.fillRoundedRect(card, 10, theme.highlight);
        else if (m_unread)
            painter.fillEllipse({10, 14, 8, 8}, theme.highlight);
        if (m_unread && m_selected)
            painter.fillEllipse({10, 14, 8, 8}, theme.highlightedText);
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (localRect().contains(event.position) && onClicked)
            onClicked(m_row);
    }

private:
    Label* m_from;
    Label* m_date;
    Label* m_subject;
    Label* m_preview;
    size_t m_row = 0;
    bool m_unread = false;
    bool m_selected = false;
};

class MessageListPanel : public Column
{
public:
    // Recibe el mensaje elegido (nullptr si no hay).
    std::function<void(const Message*)> onMessageSelected;

    MessageListPanel()
    {
        setMargins({10, 8, 10, 0});
        setSpacing(8);

        m_search = addChild<SearchField>("Buscar");
        m_search->setLayoutHints({.fillWidth = true});
        m_search->onTextChanged = [this] { applyFilter(); };

        m_list = addChild<ListView>();
        m_list->setLayoutHints({.fillWidth = true, .fillHeight = true});
        m_list->setRowHeight(76);
        m_list->createItem = [this] {
            auto row = std::make_unique<MessageRow>();
            row->onClicked = [this](size_t index) { select(index); };
            return row;
        };
        m_list->bindItem = [this](View* item, size_t row) {
            static_cast<MessageRow*>(item)->bind(*m_visible[row], row, row == m_selected);
        };
    }

    void setMessages(const std::vector<Message>* messages)
    {
        m_all = messages;
        m_search->setText({});
        applyFilter();
    }

private:
    static std::string lower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        return text;
    }

    void applyFilter()
    {
        const std::string needle = lower(m_search->text());
        m_visible.clear();
        if (m_all) {
            for (const Message& message : *m_all) {
                if (needle.empty() || lower(message.from).find(needle) != std::string::npos
                    || lower(message.subject).find(needle) != std::string::npos
                    || lower(message.body).find(needle) != std::string::npos)
                    m_visible.push_back(&message);
            }
        }
        m_selected = kNone;
        m_list->setRowCount(m_visible.size());
        m_list->reload();
        if (onMessageSelected)
            onMessageSelected(nullptr);
    }

    void select(size_t index)
    {
        if (index >= m_visible.size())
            return;
        m_selected = index;
        m_list->reload();
        if (onMessageSelected)
            onMessageSelected(m_visible[index]);
    }

    static constexpr size_t kNone = static_cast<size_t>(-1);

    SearchField* m_search;
    ListView* m_list;
    const std::vector<Message>* m_all = nullptr;
    std::vector<const Message*> m_visible;
    size_t m_selected = kNone;
};

} // namespace mail
