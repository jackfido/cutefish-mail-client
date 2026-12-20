#include "html_view.h"

#include <cstdint>
#include <vector>
#include <WebKit/WKContext.h>
#include <WebKit/WKContextConfigurationRef.h>
#include <WebKit/WKContextSandbox.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPageConfigurationRef.h>
#include <WebKit/WKPageNavigationClient.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKType.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKView.h>
#include <WebKit/WKWebsiteDataStoreRef.h>

#include <cstdio>
#include <cstdlib>
#include <map>

#include "glib_bridge.h"
#include "ui/application.h"
#include "ui/canvas_2d.h"
#include "ui/painter.h"
#include "ui/window.h"

namespace mail {

using namespace ::cutefish::ui;

namespace {

std::string toStdString(WKStringRef string)
{
    if (!string)
        return {};
    std::string out(WKStringGetMaximumUTF8CStringSize(string), '\0');
    out.resize(WKStringGetUTF8CString(string, out.data(), out.size()));
    if (!out.empty() && out.back() == '\0')
        out.pop_back();
    return out;
}

// Contexto y puente de GLib: uno por proceso.
struct SharedWebKit
{
    WKContextRef context = nullptr;
    WKWebsiteDataStoreRef dataStore = nullptr; // efimero: sin cookies ni cache en disco
    std::unique_ptr<GLibBridge> bridge;
};

SharedWebKit& shared()
{
    static SharedWebKit s;
    if (!s.context) {
        s.bridge = std::make_unique<GLibBridge>(Application::instance()->loop());
        WKContextConfigurationRef configuration = WKContextConfigurationCreate();
        s.context = WKContextCreateWithConfiguration(configuration);
        WKRelease(configuration);
        WKContextSetSandboxEnabled(s.context, true); // bubblewrap + seccomp
        s.dataStore = WKWebsiteDataStoreCreateNonPersistentDataStore();
    }
    return s;
}

uint32_t modifiers(uint32_t m)
{
    // los bits del toolkit (Shift, Control, Alt, Super) coinciden con los de WebKit (Shift, Control, Alt, Meta)
    return m & 0xF;
}

} // namespace

struct HtmlView::Impl
{
    HtmlView* owner = nullptr;
    WKViewRef view = nullptr;
    WKPageRef page = nullptr;
    std::map<uint64_t, DmaBufImage> buffers;
    uint64_t current = 0;
    uint64_t previous = 0;
    bool framePending = false;
    PointF lastPosition;
    uint32_t buttonsDown = 0;
    bool flipVertical = false;

    static Impl* from(const void* clientInfo) { return static_cast<Impl*>(const_cast<void*>(clientInfo)); }

    // --- WKViewClient ---------------------------------------------------------
    static void bufferCreated(WKViewRef, const WKViewBuffer* buffer, const void* info)
    {
        Impl* self = from(info);
        if (buffer->type != kWKViewBufferTypeDMABuf) {
            std::fprintf(stderr, "cutefish-mail: WebKit entrego un buffer en memoria compartida; no soportado\n");
            return;
        }
        std::vector<DmaBufImage::Plane> planes;
        for (uint32_t i = 0; i < buffer->planeCount && i < 4; ++i)
            planes.push_back({buffer->fds[i], buffer->offsets[i], buffer->strides[i]});
        self->buffers[buffer->identifier]
            = DmaBufImage(int(buffer->width), int(buffer->height), buffer->fourcc, buffer->modifier, planes);
    }

    static void bufferDestroyed(WKViewRef, uint64_t id, const void* info)
    {
        Impl* self = from(info);
        self->buffers.erase(id);
        if (self->current == id)
            self->current = 0;
        if (self->previous == id)
            self->previous = 0;
    }

    static void frame(WKViewRef, uint64_t id, const WKRect*, size_t, int renderingFence, const void* info)
    {
        Impl* self = from(info);
        const auto it = self->buffers.find(id);
        if (it == self->buffers.end()) {
            if (renderingFence >= 0)
                ::close(renderingFence);
            return;
        }
        if (renderingFence >= 0)
            it->second.setReadyFence(renderingFence); // el toolkit toma el descriptor
        if (self->current != id)
            self->previous = self->current;
        self->current = id;
        self->framePending = true;
        self->owner->requestPaint();
    }

    static void setCursor(WKViewRef, const char* name, const void* info)
    {
        const std::string n = name ? name : "";
        CursorShape shape = CursorShape::Default;
        if (n == "pointer" || n == "hand")
            shape = CursorShape::Pointer;
        else if (n == "text" || n == "ibeam")
            shape = CursorShape::Text;
        from(info)->owner->setCursorShape(shape);
    }

    // --- navegacion: la pagina nunca navega sola --------------------------------------
    static void decidePolicy(WKPageRef, WKNavigationActionRef action, WKFramePolicyListenerRef listener, WKTypeRef,
                             const void* info)
    {
        Impl* self = from(info);
        WKURLRequestRef request = WKNavigationActionCopyRequest(action);
        WKURLRef url = WKURLRequestCopyURL(request);
        WKStringRef urlString = url ? WKURLCopyString(url) : nullptr;
        const std::string target = toStdString(urlString);
        if (urlString) WKRelease(urlString);
        if (url) WKRelease(url);
        if (request) WKRelease(request);

        const bool isLink = WKNavigationActionGetNavigationType(action) == kWKFrameNavigationTypeLinkClicked;
        const bool isOurDocument = target.rfind("about:", 0) == 0;
        if (isLink) {
            if (self->owner->onLinkActivated && !target.empty())
                self->owner->onLinkActivated(target);
            WKFramePolicyListenerIgnore(listener);
        } else if (isOurDocument) {
            WKFramePolicyListenerUse(listener);
        } else {
            WKFramePolicyListenerIgnore(listener); // recargas, formularios, redirecciones...
        }
    }

    void create()
    {
        SharedWebKit& wk = shared();
        WKPreferencesRef preferences = WKPreferencesCreate();
        WKPreferencesSetJavaScriptEnabled(preferences, false);
        WKPreferencesSetJavaScriptCanOpenWindowsAutomatically(preferences, false);
        WKPreferencesSetFullScreenEnabled(preferences, false);

        WKPageConfigurationRef configuration = WKPageConfigurationCreate();
        WKPageConfigurationSetContext(configuration, wk.context);
        WKPageConfigurationSetPreferences(configuration, preferences);
        WKPageConfigurationSetWebsiteDataStore(configuration, wk.dataStore);
        WKRelease(preferences);

        view = WKViewCreate(configuration, WKSizeMake(800, 600));
        WKRelease(configuration);
        if (!view)
            return;
        page = WKViewGetPage(view);

        static WKViewClientV1 client; // los callbacks son estaticos; clientInfo apunta a este Impl
        client = {};
        client.base.version = 1;
        client.base.clientInfo = this;
        client.bufferCreated = &Impl::bufferCreated;
        client.bufferDestroyed = &Impl::bufferDestroyed;
        client.frame = &Impl::frame;
        client.setCursor = &Impl::setCursor;
        WKViewSetViewClient(view, &client.base);

        WKPageNavigationClientV0 navigation = {};
        navigation.base.version = 0;
        navigation.base.clientInfo = this;
        navigation.decidePolicyForNavigationAction = &Impl::decidePolicy;
        WKPageSetPageNavigationClient(page, &navigation.base);

        WKViewSetInWindow(view, true);
        WKViewSetVisible(view, true);
        WKViewSetActive(view, true);
        WKViewSetDarkAppearance(view, false);
        flipVertical = std::getenv("CUTEFISH_MAIL_WEB_MIRROR") != nullptr;
    }

    ~Impl()
    {
        if (view) {
            WKViewSetViewClient(view, nullptr);
            if (page)
                WKPageClose(page);
            WKRelease(view);
        }
    }
};

HtmlView::HtmlView()
    : d(std::make_unique<Impl>())
{
    d->owner = this;
    d->create();
}

HtmlView::~HtmlView() = default;

bool HtmlView::isAvailable() const { return d->view != nullptr; }

void HtmlView::loadHtml(const std::string& html)
{
    if (!d->page)
        return;
    WKStringRef string = WKStringCreateWithUTF8CString(html.c_str());
    WKURLRef base = WKURLCreateWithUTF8CString("about:blank");
    WKPageLoadHTMLString(d->page, string, base);
    WKRelease(base);
    WKRelease(string);
}

void HtmlView::setPageVisible(bool visible)
{
    if (d->view)
        WKViewSetVisible(d->view, visible);
}

void HtmlView::layout()
{
    if (!d->view)
        return;
    if (Window* w = window())
        WKViewSetDeviceScaleFactor(d->view, w->scale());
    WKViewSetSize(d->view, WKSizeMake(geometry().width, geometry().height));
}

void HtmlView::paint(Painter& painter)
{
    painter.fillRoundedRect(localRect(), 0, Color::rgb(0xFFFFFF));
    if (!d->view)
        return;
    const auto it = d->buffers.find(d->current);
    if (it != d->buffers.end()) {
        Canvas2D canvas(painter);
        canvas.drawDmaBufImage(it->second, localRect(), d->flipVertical);
    }
    if (d->framePending) {
        d->framePending = false;
        WKViewFrameDisplayed(d->view);
        if (d->previous && d->previous != d->current) {
            WKViewReleaseBuffer(d->view, d->previous, -1);
            d->previous = 0;
        }
    }
}

static WKMouseEvent mouseEvent(WKEventType type, const PointerEvent& e, uint32_t buttons)
{
    WKMouseEvent m = {};
    m.type = type;
    switch (e.button) {
    case MouseButton::Left: m.button = kWKEventMouseButtonLeftButton; break;
    case MouseButton::Middle: m.button = kWKEventMouseButtonMiddleButton; break;
    case MouseButton::Right: m.button = kWKEventMouseButtonRightButton; break;
    case MouseButton::Back: m.button = kWKEventMouseButtonBackButton; break;
    case MouseButton::Forward: m.button = kWKEventMouseButtonForwardButton; break;
    }
    if (type == kWKEventMouseMove && buttons == 0)
        m.button = kWKEventMouseButtonNoButton;
    m.buttons = WKEventMouseButtons(buttons);
    m.position = WKPointMake(e.position.x, e.position.y);
    m.globalPosition = m.position;
    m.clickCount = e.clickCount;
    m.modifiers = modifiers(e.modifiers);
    return m;
}

static uint32_t buttonBit(MouseButton b)
{
    switch (b) {
    case MouseButton::Left: return kWKEventMouseButtonsLeft;
    case MouseButton::Right: return kWKEventMouseButtonsRight;
    case MouseButton::Middle: return kWKEventMouseButtonsMiddle;
    case MouseButton::Back: return kWKEventMouseButtonsBack;
    case MouseButton::Forward: return kWKEventMouseButtonsForward;
    }
    return 0;
}

void HtmlView::pointerPress(const PointerEvent& e)
{
    setFocus();
    d->lastPosition = e.position;
    d->buttonsDown |= buttonBit(e.button);
    if (d->view) {
        const WKMouseEvent m = mouseEvent(kWKEventMouseDown, e, d->buttonsDown);
        WKViewSendMouseEvent(d->view, &m);
    }
}

void HtmlView::pointerRelease(const PointerEvent& e)
{
    d->lastPosition = e.position;
    d->buttonsDown &= ~buttonBit(e.button);
    if (d->view) {
        const WKMouseEvent m = mouseEvent(kWKEventMouseUp, e, d->buttonsDown);
        WKViewSendMouseEvent(d->view, &m);
    }
}

void HtmlView::pointerMove(const PointerEvent& e)
{
    d->lastPosition = e.position;
    if (d->view) {
        const WKMouseEvent m = mouseEvent(kWKEventMouseMove, e, d->buttonsDown);
        WKViewSendMouseEvent(d->view, &m);
    }
}

void HtmlView::hoverMove(const PointerEvent& e) { pointerMove(e); }

void HtmlView::pointerLeave()
{
    d->buttonsDown = 0;
    setCursorShape(CursorShape::Default);
}

bool HtmlView::scroll(const ScrollEvent& e)
{
    if (!d->view)
        return false;
    WKWheelEvent w = {};
    w.position = WKPointMake(d->lastPosition.x, d->lastPosition.y);
    w.globalPosition = w.position;
    // Convencion de Wayland (positivo = hacia abajo); WebKit la invierte internamente.
    w.delta = WKSizeMake(e.deltaX, e.deltaY);
    w.wheelTicks = WKSizeMake(e.value120X / 120.0, e.value120Y / 120.0);
    w.phase = e.stop ? kWKWheelEventPhaseEnded : kWKWheelEventPhaseChanged;
    w.momentumPhase = kWKWheelEventPhaseNone;
    w.hasPreciseDeltas = e.precise;
    w.modifiers = modifiers(e.modifiers);
    WKViewSendWheelEvent(d->view, &w);
    return true;
}

static bool sendKey(WKViewRef view, WKEventType type, const KeyEvent& e)
{
    if (!view)
        return false;
    WKKeyboardEvent k = {};
    k.type = type;
    k.keysym = e.key;
    k.keycode = e.keycode;
    k.text = e.text.c_str();
    k.isAutoRepeat = e.repeat;
    k.modifiers = modifiers(e.modifiers);
    WKViewSendKeyboardEvent(view, &k);
    return true;
}

bool HtmlView::keyPress(const KeyEvent& e) { return sendKey(d->view, kWKEventKeyDown, e); }
bool HtmlView::keyRelease(const KeyEvent& e) { return sendKey(d->view, kWKEventKeyUp, e); }

void HtmlView::focusIn(FocusReason)
{
    if (d->view)
        WKViewSetFocused(d->view, true);
}

void HtmlView::focusOut()
{
    if (d->view)
        WKViewSetFocused(d->view, false);
}

} // namespace mail
