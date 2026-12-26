// Piezas visuales comunes del estilo "Mail de macOS": paneles opacos, barras superiores de 52 px
// que arrastran la ventana, separadores finos y el avatar con iniciales.
#pragma once

#include <cstdint>
#include <vector>
#include <algorithm>
#include <cctype>
#include <functional>
#include <string>

#include "tr.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "ui/view.h"
#include "ui/window.h"

namespace mail {

using namespace cutefish::ui;

constexpr double kBandHeight = 52; // alto de la barra superior de cada columna

inline Color themeColor(ColorId id) { return ColorRecipe(id).resolve(); }
inline Color hairlineColor() { return themeColor(ColorId::Separator); }

// Panel con fondo opaco. Sobre la ventana translucida (con desenfoque), solo la barra lateral deja ver el
// fondo; la lista y el lector se pintan opacos, como en las aplicaciones de macOS.
class Pane : public Column
{
public:
    explicit Pane(bool leftBorder = true)
        : m_leftBorder(leftBorder)
    {
    }

protected:
    void paint(Painter& painter) override
    {
        painter.fillRoundedRect(localRect(), 0, themeColor(ColorId::Background));
        if (m_leftBorder)
            painter.fillRoundedRect({0, 0, 1, geometry().height}, 0, hairlineColor());
    }

private:
    bool m_leftBorder;
};

// Barra superior de una columna (donde macOS pone la barra de herramientas). Un clic en un hueco arrastra la
// ventana y un doble clic la maximiza, igual que el encabezado del sistema.
class Band : public Row
{
public:
    explicit Band(bool bottomLine = true)
        : m_bottomLine(bottomLine)
    {
        setMargins({14, 0, 12, 0});
        setSpacing(4);
        setLayoutHints({.fillWidth = true, .preferredHeight = kBandHeight});
    }

    bool acceptsPointer() const override { return true; }

protected:
    void pointerPress(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left || !window())
            return;
        if (event.clickCount >= 2)
            window()->setMaximized(!window()->states().maximized);
        else
            window()->startMove();
    }

    void paint(Painter& painter) override
    {
        if (m_bottomLine)
            painter.fillRoundedRect({0, geometry().height - 1, geometry().width, 1}, 0, hairlineColor());
    }

private:
    bool m_bottomLine;
};

// Linea horizontal de 1 px.
class HairLine : public View
{
public:
    HairLine() { setLayoutHints({.fillWidth = true, .preferredHeight = 1}); }
    SizeF sizeHint() const override { return {1, 1}; }

protected:
    void paint(Painter& painter) override { painter.fillRoundedRect(localRect(), 0, hairlineColor()); }
};

// Circulo con las iniciales del remitente (macOS muestra la foto del contacto o este monograma).
class AvatarView : public View
{
public:
    explicit AvatarView(double size = 40)
        : m_size(size)
        , m_initials(addChild<Label>())
    {
        m_initials->setTextAlignment(Label::TextAlignment::Center);
        m_initials->setVerticallyCentered(true);
        m_initials->setWeight(600);
        m_initials->setFontSize(size * 0.38);
        m_initials->setColor(Color::rgb(0xFFFFFF));
        setLayoutHints({.alignment = Alignment::Start, .preferredWidth = size, .preferredHeight = size});
    }

    SizeF sizeHint() const override { return {m_size, m_size}; }

    void setPerson(const std::string& name, const std::string& email)
    {
        m_initials->setText(initialsOf(name, email));
        m_color = paletteColor(email.empty() ? name : email);
        requestPaint();
    }

    // "Ana García" -> "AG"; "ana@x.com" -> "A"
    static std::string initialsOf(const std::string& name, const std::string& email)
    {
        auto firstChar = [](const std::string& word) {
            if (word.empty())
                return std::string();
            const unsigned char c = static_cast<unsigned char>(word[0]);
            size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
            std::string ch = word.substr(0, std::min(n, word.size()));
            if (n == 1)
                ch[0] = char(std::toupper(c));
            return ch;
        };
        std::string source = name.empty() ? email.substr(0, email.find('@')) : name;
        std::vector<std::string> words;
        std::string word;
        for (const char c : source + " ") {
            if (c == ' ' || c == '.' || c == '_' || c == '-') {
                if (!word.empty() && std::isalnum(static_cast<unsigned char>(word[0])) | (static_cast<unsigned char>(word[0]) >= 0x80))
                    words.push_back(word);
                word.clear();
            } else {
                word += c;
            }
        }
        if (words.empty())
            return "?";
        return words.size() == 1 ? firstChar(words.front()) : firstChar(words.front()) + firstChar(words.back());
    }

protected:
    void layout() override { m_initials->setGeometry(localRect()); }
    void paint(Painter& painter) override { painter.fillEllipse(localRect(), m_color); }

private:
    static Color paletteColor(const std::string& key)
    {
        static const uint32_t palette[] = {0x8A97A6, 0x5E8FD0, 0x6BB38A, 0xD0905E, 0xB56BC4, 0xC46B7B, 0x8A7BD0, 0x5EA7B8};
        uint32_t hash = 2166136261u;
        for (const char c : key)
            hash = (hash ^ uint32_t(std::tolower(static_cast<unsigned char>(c)))) * 16777619u;
        return Color::rgb(palette[hash % (sizeof(palette) / sizeof(palette[0]))]);
    }

    double m_size;
    Label* m_initials;
    Color m_color = Color::rgb(0x8A97A6);
};

} // namespace mail
