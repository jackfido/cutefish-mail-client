// Visor de HTML con cutefish-webkit, para mostrar el cuerpo de los correos.
// Solo se compila con CUTEFISH_MAIL_WITH_WEBKIT (ver CMakeLists.txt).
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "ui/view.h"

namespace mail {

class HtmlView : public ::cutefish::ui::View
{
public:
    HtmlView();
    ~HtmlView() override;

    // false si WebKit no pudo arrancar (el lector usa entonces el texto plano).
    bool isAvailable() const;

    // HTML ya saneado con mailcore::prepareHtml().
    void loadHtml(const std::string& html);

    // Pausa el renderizado cuando el visor no se ve.
    void setPageVisible(bool visible);

    // Un clic en un enlace: la pagina nunca navega por si sola.
    std::function<void(const std::string& url)> onLinkActivated;

    bool acceptsPointer() const override { return true; }
    bool acceptsFocus() const override { return true; }

protected:
    void layout() override;
    void paint(::cutefish::ui::Painter& painter) override;
    void pointerPress(const ::cutefish::ui::PointerEvent& event) override;
    void pointerMove(const ::cutefish::ui::PointerEvent& event) override;
    void pointerRelease(const ::cutefish::ui::PointerEvent& event) override;
    void hoverMove(const ::cutefish::ui::PointerEvent& event) override;
    void pointerLeave() override;
    bool scroll(const ::cutefish::ui::ScrollEvent& event) override;
    bool keyPress(const ::cutefish::ui::KeyEvent& event) override;
    bool keyRelease(const ::cutefish::ui::KeyEvent& event) override;
    void focusIn(::cutefish::ui::FocusReason reason) override;
    void focusOut() override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mail
