/// UzEngine Platform Window — Linux Implementation (X11, also under Wayland through XWayland)
///
/// The interface of `platform/windows/platform_window.h`. Files dropped on the window are not
/// taken: `SetFileDropCallback` has no caller here. The X screen counts as one monitor.

#include "platform_window.h"
#include "input.h"
#include "log.h"
#include "x11_api.h"

#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

UZ_DEFINE_LOG_CATEGORY(Window, Trace);

namespace uz {

namespace {

struct LoadedX11 {
    X11Api api;
    bool ok = false;

    LoadedX11() {
        void* library = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) {
            UZ_LOG(Window, Error, "{}", dlerror());
            return;
        }
        ok = true;
        const auto resolve = [&](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
            if (function == nullptr) {
                UZ_LOG(Window, Error, "libX11.so.6 has no {}", name);
                ok = false;
            }
        };
        resolve(api.OpenDisplay, "XOpenDisplay");
        resolve(api.CloseDisplay, "XCloseDisplay");
        resolve(api.SetErrorHandler, "XSetErrorHandler");
        resolve(api.SetIOErrorExitHandler, "XSetIOErrorExitHandler");
        resolve(api.GetDefault, "XGetDefault");
        resolve(api.InternAtom, "XInternAtom");
        resolve(api.CreateSimpleWindow, "XCreateSimpleWindow");
        resolve(api.DestroyWindow, "XDestroyWindow");
        resolve(api.SelectInput, "XSelectInput");
        resolve(api.SetWMProtocols, "XSetWMProtocols");
        resolve(api.SetWMNormalHints, "XSetWMNormalHints");
        resolve(api.SetClassHint, "XSetClassHint");
        resolve(api.ChangeProperty, "XChangeProperty");
        resolve(api.GetWindowProperty, "XGetWindowProperty");
        resolve(api.ChangeWindowAttributes, "XChangeWindowAttributes");
        resolve(api.MapRaised, "XMapRaised");
        resolve(api.WithdrawWindow, "XWithdrawWindow");
        resolve(api.IconifyWindow, "XIconifyWindow");
        resolve(api.SendEvent, "XSendEvent");
        resolve(api.Pending, "XPending");
        resolve(api.NextEvent, "XNextEvent");
        resolve(api.LookupKeysym, "XLookupKeysym");
        resolve(api.LookupString, "XLookupString");
        resolve(api.SetDetectableAutoRepeat, "XkbSetDetectableAutoRepeat");
        resolve(api.Flush, "XFlush");
        resolve(api.Free, "XFree");
        resolve(api.CreatePixmap, "XCreatePixmap");
        resolve(api.FreePixmap, "XFreePixmap");
        resolve(api.CreateGC, "XCreateGC");
        resolve(api.FreeGC, "XFreeGC");
        resolve(api.CreateImage, "XCreateImage");
        resolve(api.PutImage, "XPutImage");
        resolve(api.SetWindowBackgroundPixmap, "XSetWindowBackgroundPixmap");
        resolve(api.ClearWindow, "XClearWindow");
        // Xlib's own handler ends the process on any refused request.
        if (ok) {
            api.SetErrorHandler([](Display*, XErrorEvent* error) {
                UZ_LOG(Window, Error, "X11 request {} refused: error {}", static_cast<int>(error->request_code),
                       static_cast<int>(error->error_code));
                return 0;
            });
        }
    }
};

/// The scale of `Xft.dpi`, which desktops set from their display scale (96 is 100%).
float DpiScale(const X11Api& x11, Display* display) {
    const char* dpi = x11.GetDefault(display, "Xft", "dpi");
    const float value = dpi != nullptr ? std::strtof(dpi, nullptr) : 96.0f;
    return value >= 48.0f && value <= 960.0f ? value / 96.0f : 1.0f;
}

/// The `Key` (a Windows virtual-key code) of `symbol`, read without its modifiers.
uint16_t KeyOf(KeySym symbol) {
    if (symbol >= XK_a && symbol <= XK_z) return static_cast<uint16_t>('A' + (symbol - XK_a));
    if (symbol >= XK_0 && symbol <= XK_9) return static_cast<uint16_t>('0' + (symbol - XK_0));
    if (symbol >= XK_F1 && symbol <= XK_F12) return static_cast<uint16_t>(static_cast<uint16_t>(Key::F1) + (symbol - XK_F1));
    const auto key = [symbol]() {
        switch (symbol) {
        case XK_Escape:       return Key::Escape;
        case XK_Tab:          return Key::Tab;
        case XK_space:        return Key::Space;
        case XK_Return:
        case XK_KP_Enter:     return Key::Enter;
        case XK_BackSpace:    return Key::Backspace;
        case XK_Shift_L:      return Key::LeftShift;
        case XK_Shift_R:      return Key::RightShift;
        case XK_Control_L:    return Key::LeftCtrl;
        case XK_Control_R:    return Key::RightCtrl;
        case XK_Alt_L:        return Key::LeftAlt;
        case XK_Alt_R:
        case XK_ISO_Level3_Shift: return Key::RightAlt;
        case XK_Left:         return Key::Left;
        case XK_Up:           return Key::Up;
        case XK_Right:        return Key::Right;
        case XK_Down:         return Key::Down;
        case XK_Delete:       return Key::Delete;
        case XK_Insert:       return Key::Insert;
        case XK_Home:         return Key::Home;
        case XK_End:          return Key::End;
        case XK_Page_Up:      return Key::PageUp;
        case XK_Page_Down:    return Key::PageDown;
        case XK_grave:
        case XK_dead_grave:   return Key::Grave;
        default:              return Key::Unknown;
        }
    }();
    return static_cast<uint16_t>(key);
}

} // anonymous namespace

const X11Api* LoadX11() {
    static const LoadedX11 loaded;
    return loaded.ok ? &loaded.api : nullptr;
}

struct PlatformWindow::X11Window {
    const X11Api& x11;
    Display* display = nullptr;
    ::Window window = 0;
    bool connected = true;  ///< False once the X server is gone.
    Atom protocols = 0;
    Atom deleteWindow = 0;
    Atom state = 0;
    Atom stateHidden = 0;
    Atom stateFullscreen = 0;
    Atom stateMaximizedH = 0;
    Atom stateMaximizedV = 0;
    Atom name = 0;
    Atom utf8 = 0;

    ::Window Root() const { return DefaultRootWindow(display); }

    /// Asks the window manager to add (`on`) or remove up to two window states.
    void RequestState(bool on, Atom first, Atom second) const {
        XEvent event{};
        event.xclient.type = ClientMessage;
        event.xclient.window = window;
        event.xclient.message_type = state;
        event.xclient.format = 32;
        event.xclient.data.l[0] = on ? 1 : 0;
        event.xclient.data.l[1] = static_cast<long>(first);
        event.xclient.data.l[2] = static_cast<long>(second);
        event.xclient.data.l[3] = 1;  // from an application
        x11.SendEvent(display, Root(), 0, SubstructureRedirectMask | SubstructureNotifyMask, &event);
        x11.Flush(display);
    }

    /// The states the window manager holds for the window.
    std::vector<Atom> States() const {
        Atom type = 0;
        int format = 0;
        unsigned long count = 0, left = 0;
        unsigned char* data = nullptr;
        std::vector<Atom> states;
        if (x11.GetWindowProperty(display, window, state, 0, 64, 0, XA_ATOM, &type, &format, &count, &left,
                                  &data) == 0 && data != nullptr) {
            if (type == XA_ATOM && format == 32) {
                states.assign(reinterpret_cast<Atom*>(data), reinterpret_cast<Atom*>(data) + count);
            }
            x11.Free(data);
        }
        return states;
    }
};

bool PlatformWindow::Create(const WindowDesc& desc) {
    if (m_x11 != nullptr) return true;
    const X11Api* x11 = LoadX11();
    if (x11 == nullptr) return false;
    Display* display = x11->OpenDisplay(nullptr);
    if (display == nullptr) {
        UZ_LOG(Window, Error, "XOpenDisplay failed: no X server at DISPLAY");
        return false;
    }
    m_x11 = new X11Window{*x11, display};
    // A lost X server closes the window instead of the process.
    x11->SetIOErrorExitHandler(display, [](Display*, void* native) { static_cast<X11Window*>(native)->connected = false; },
                               m_x11);

    m_dpiScale = DpiScale(*x11, display);
    m_width = static_cast<int32_t>(static_cast<float>(desc.width) * m_dpiScale);
    m_height = static_cast<int32_t>(static_cast<float>(desc.height) * m_dpiScale);
    m_minWidth = desc.minWidth;
    m_minHeight = desc.minHeight;
    m_x11->window = x11->CreateSimpleWindow(display, m_x11->Root(), 0, 0, static_cast<unsigned>(m_width),
                                            static_cast<unsigned>(m_height), 0, 0, 0);
    XSetWindowAttributes attributes{};
    attributes.bit_gravity = NorthWestGravity;  // a resize keeps the pixels until the next frame
    x11->ChangeWindowAttributes(display, m_x11->window, CWBitGravity, &attributes);
    x11->SelectInput(display, m_x11->window,
                     StructureNotifyMask | PropertyChangeMask | FocusChangeMask | KeyPressMask | KeyReleaseMask |
                         ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    x11->SetDetectableAutoRepeat(display, 1, nullptr);  // a held key repeats as presses, as on Windows

    const auto atom = [&](const char* name) { return x11->InternAtom(display, name, 0); };
    m_x11->protocols = atom("WM_PROTOCOLS");
    m_x11->deleteWindow = atom("WM_DELETE_WINDOW");
    m_x11->state = atom("_NET_WM_STATE");
    m_x11->stateHidden = atom("_NET_WM_STATE_HIDDEN");
    m_x11->stateFullscreen = atom("_NET_WM_STATE_FULLSCREEN");
    m_x11->stateMaximizedH = atom("_NET_WM_STATE_MAXIMIZED_HORZ");
    m_x11->stateMaximizedV = atom("_NET_WM_STATE_MAXIMIZED_VERT");
    m_x11->name = atom("_NET_WM_NAME");
    m_x11->utf8 = atom("UTF8_STRING");
    x11->SetWMProtocols(display, m_x11->window, &m_x11->deleteWindow, 1);

    XSizeHints hints{};
    hints.flags = PMinSize;
    hints.min_width = desc.resizable ? m_minWidth : m_width;
    hints.min_height = desc.resizable ? m_minHeight : m_height;
    if (!desc.resizable) {
        hints.flags |= PMaxSize;
        hints.max_width = m_width;
        hints.max_height = m_height;
    }
    x11->SetWMNormalHints(display, m_x11->window, &hints);
    char instance[] = "uzengine";
    char group[] = "UzEngine";
    XClassHint classHint{instance, group};
    x11->SetClassHint(display, m_x11->window, &classHint);
    const long process = ::getpid();
    x11->ChangeProperty(display, m_x11->window, atom("_NET_WM_PID"), XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&process), 1);
    SetTitle(desc.title);
    if (desc.fullscreen) {
        x11->ChangeProperty(display, m_x11->window, m_x11->state, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(&m_x11->stateFullscreen), 1);
        TransitionState(WindowState::FullscreenBorderless);
    }
    x11->Flush(display);
    m_open = true;
    UZ_LOG(Window, Info, "Window created: {}x{} ({})", m_width, m_height, desc.fullscreen ? "fullscreen" : "windowed");
    return true;
}

void PlatformWindow::Destroy() {
    if (m_x11 == nullptr) return;
    if (m_x11->connected) m_x11->x11.DestroyWindow(m_x11->display, m_x11->window);
    m_x11->x11.CloseDisplay(m_x11->display);
    delete m_x11;
    m_x11 = nullptr;
    m_open = false;
    UZ_LOG(Window, Info, "Window destroyed");
}

PlatformWindow::~PlatformWindow() {
    Destroy();
}

bool PlatformWindow::PumpMessages() {
    if (m_x11 == nullptr) return false;
    const X11Api& x11 = m_x11->x11;
    while (m_x11->connected && x11.Pending(m_x11->display) > 0) {
        XEvent event;
        x11.NextEvent(m_x11->display, &event);
        if (!m_x11->connected) break;
        switch (event.type) {
        case ClientMessage:
            if (event.xclient.message_type == m_x11->protocols &&
                static_cast<Atom>(event.xclient.data.l[0]) == m_x11->deleteWindow) {
                m_open = false;
                UZ_LOG(Window, Info, "Window close requested");
            }
            break;
        case ConfigureNotify:
            if (event.xconfigure.width != m_width || event.xconfigure.height != m_height) {
                m_width = event.xconfigure.width;
                m_height = event.xconfigure.height;
                m_resized = true;
            }
            break;
        case PropertyNotify: {
            if (event.xproperty.atom != m_x11->state) break;
            const std::vector<Atom> states = m_x11->States();
            const auto has = [&](Atom state) { return std::find(states.begin(), states.end(), state) != states.end(); };
            m_minimized = has(m_x11->stateHidden);
            TransitionState(m_minimized ? WindowState::Minimized
                            : has(m_x11->stateFullscreen) ? WindowState::FullscreenBorderless
                            : has(m_x11->stateMaximizedH) && has(m_x11->stateMaximizedV) ? WindowState::Maximized
                                                                                        : WindowState::Normal);
            break;
        }
        case FocusIn:
        case FocusOut:
            m_focused = event.type == FocusIn;
            break;
        case KeyPress:
        case KeyRelease: {
            if (m_input == nullptr) break;
            const uint16_t key = KeyOf(x11.LookupKeysym(&event.xkey, 0));
            if (event.type == KeyRelease) {
                m_input->OnKeyUp(key);
                break;
            }
            m_input->OnKeyDown(key);
            char text[16];
            KeySym symbol = 0;
            const int length = x11.LookupString(&event.xkey, text, sizeof(text), &symbol, nullptr);
            for (int i = 0; i < length; ++i) m_input->OnChar(static_cast<unsigned char>(text[i]));
            break;
        }
        case ButtonPress:
        case ButtonRelease: {
            if (m_input == nullptr) break;
            const bool down = event.type == ButtonPress;
            switch (event.xbutton.button) {
            case Button1: m_input->OnMouseButton(MouseButton::Left, down); break;
            case Button2: m_input->OnMouseButton(MouseButton::Middle, down); break;
            case Button3: m_input->OnMouseButton(MouseButton::Right, down); break;
            case Button4: if (down) m_input->OnMouseScroll(1.0f); break;
            case Button5: if (down) m_input->OnMouseScroll(-1.0f); break;
            case 8: m_input->OnMouseButton(MouseButton::X1, down); break;
            case 9: m_input->OnMouseButton(MouseButton::X2, down); break;
            default: break;
            }
            break;
        }
        case MotionNotify:
            if (m_input != nullptr) {
                m_input->OnMouseMove(static_cast<float>(event.xmotion.x), static_cast<float>(event.xmotion.y));
            }
            break;
        default:
            break;
        }
    }
    if (!m_x11->connected && m_open) {
        m_open = false;
        UZ_LOG(Window, Error, "the X server is gone");
    }
    return m_open;
}

void PlatformWindow::Show() {
    if (m_x11 == nullptr) return;
    m_x11->x11.MapRaised(m_x11->display, m_x11->window);
    m_x11->x11.Flush(m_x11->display);
}

void PlatformWindow::Hide() {
    if (m_x11 == nullptr) return;
    m_x11->x11.WithdrawWindow(m_x11->display, m_x11->window, DefaultScreen(m_x11->display));
    m_x11->x11.Flush(m_x11->display);
}

NativeWindowHandle PlatformWindow::GetNativeHandle() const {
    return m_x11 != nullptr ? reinterpret_cast<NativeWindowHandle>(m_x11->window) : nullptr;
}

NativeDisplayHandle PlatformWindow::GetNativeDisplayHandle() const {
    return m_x11 != nullptr ? m_x11->display : nullptr;
}

void PlatformWindow::TransitionState(WindowState newState) {
    if (m_state == newState) return;
    const WindowState old = m_state;
    m_state = newState;
    if (m_stateChangeCb) {
        m_stateChangeCb(old, newState, m_stateChangeUserData);
    }
    UZ_LOG(Window, Info, "Window state: {} -> {}", static_cast<int>(old), static_cast<int>(newState));
}

void PlatformWindow::Minimize() {
    if (m_x11 == nullptr) return;
    m_x11->x11.IconifyWindow(m_x11->display, m_x11->window, DefaultScreen(m_x11->display));
    m_x11->x11.Flush(m_x11->display);
}

void PlatformWindow::Maximize() {
    if (m_x11 != nullptr) m_x11->RequestState(true, m_x11->stateMaximizedH, m_x11->stateMaximizedV);
}

void PlatformWindow::Restore() {
    if (m_x11 == nullptr) return;
    if (!m_minimized) m_x11->RequestState(false, m_x11->stateMaximizedH, m_x11->stateMaximizedV);
    Show();
}

void PlatformWindow::SetFullscreen() {
    if (m_x11 == nullptr || m_state == WindowState::FullscreenBorderless) return;
    m_x11->RequestState(true, m_x11->stateFullscreen, 0);
}

void PlatformWindow::SetWindowed() {
    if (m_x11 == nullptr || m_state != WindowState::FullscreenBorderless) return;
    m_x11->RequestState(false, m_x11->stateFullscreen, 0);
}

void PlatformWindow::SetTitle(const char* title) {
    if (m_x11 == nullptr || title == nullptr) return;
    for (const Atom property : {m_x11->name, Atom{XA_WM_NAME}}) {
        m_x11->x11.ChangeProperty(m_x11->display, m_x11->window, property, m_x11->utf8, 8, PropModeReplace,
                                  reinterpret_cast<const unsigned char*>(title), static_cast<int>(std::strlen(title)));
    }
    m_x11->x11.Flush(m_x11->display);
}

std::vector<MonitorInfo> EnumerateMonitors() {
    const X11Api* x11 = LoadX11();
    Display* display = x11 != nullptr ? x11->OpenDisplay(nullptr) : nullptr;
    if (display == nullptr) return {};
    MonitorInfo screen;
    const char* name = DisplayString(display);
    std::strncpy(screen.name, name, sizeof(screen.name) - 1);
    screen.width = screen.workW = DisplayWidth(display, DefaultScreen(display));
    screen.height = screen.workH = DisplayHeight(display, DefaultScreen(display));
    screen.dpiScale = DpiScale(*x11, display);
    screen.dpi = static_cast<uint32_t>(screen.dpiScale * 96.0f + 0.5f);
    screen.isPrimary = true;
    x11->CloseDisplay(display);
    return {screen};
}

int PlatformWindow::GetCurrentMonitor() const {
    return 0;
}

void PlatformWindow::SetFullscreenOnMonitor(int monitorIndex) {
    if (monitorIndex != 0) {
        UZ_LOG(Window, Warning, "Monitor index {} out of range (0-0), using primary", monitorIndex);
    }
    SetFullscreen();
}

} // namespace uz
