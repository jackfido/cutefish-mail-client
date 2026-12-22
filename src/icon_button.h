// Boton con icono a la izquierda del texto (estilo macOS). Hereda de Button del toolkit, asi que
// conserva hover, foco, teclado (Espacio/Enter) y los colores del tema; solo agrega el icono.
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "ui/button.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/theme.h"

namespace mail {

class IconButton : public ::cutefish::ui::Button
{
public:
    explicit IconButton(std::string iconName, std::string text = {}, double iconSize = 16)
        : Button(std::move(text))
        , m_icon(addChild<::cutefish::ui::Icon>(std::move(iconName), iconSize))
        , m_iconSize(iconSize)
    {
    }

    void setIcon(std::string name) { m_icon->setIconName(std::move(name)); }

    ::cutefish::ui::SizeF sizeHint() const override
    {
        const auto& theme = ::cutefish::ui::Theme::current();
        const double text = textWidth();
        if (text <= 0.5) // solo icono: cuadrado compacto
            return {std::max(32.0, m_iconSize + 2 * theme.largeSpacing), std::max(32.0, Button::sizeHint().height)};
        const ::cutefish::ui::SizeF base = Button::sizeHint();
        return {base.width + m_iconSize + kGap, base.height};
    }

protected:
    void layout() override
    {
        Button::layout(); // coloca el texto y su color (activo/deshabilitado)
        const auto& theme = ::cutefish::ui::Theme::current();
        const double w = geometry().width;
        const double h = geometry().height;
        const double text = textWidth();
        const double gap = text > 0.5 ? kGap : 0;
        const double group = m_iconSize + gap + text;
        const double x = std::max(theme.smallSpacing, (w - group) / 2); // el conjunto icono+texto va centrado
        m_icon->setGeometry({x, (h - m_iconSize) / 2, m_iconSize, m_iconSize});
        if (auto* label = textLabel())
            label->setGeometry({x + m_iconSize + gap, 0, std::max(0.0, w - x - m_iconSize - gap), h});
        m_icon->setColor(isEnabled() ? std::nullopt : std::optional<::cutefish::ui::Color>(theme.disabledText));
    }

private:
    static constexpr double kGap = 6;

    // El primer hijo de Button es su etiqueta (la crea el constructor de Button).
    ::cutefish::ui::Label* textLabel() const
    {
        return children().empty() ? nullptr : static_cast<::cutefish::ui::Label*>(children().front().get());
    }
    double textWidth() const
    {
        const auto* label = textLabel();
        return label ? label->sizeHint().width : 0;
    }

    ::cutefish::ui::Icon* m_icon;
    double m_iconSize;
};

} // namespace mail
