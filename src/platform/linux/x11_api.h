#pragma once

/// UzEngine Xlib Loader — Linux
///
/// libX11 is loaded when the first window is made, so a program that opens none runs on a machine
/// without it.

#include "platform/linux/xlib.h"

namespace uz {

struct X11Api {
    decltype(&::XOpenDisplay) OpenDisplay = nullptr;
    decltype(&::XCloseDisplay) CloseDisplay = nullptr;
    decltype(&::XSetErrorHandler) SetErrorHandler = nullptr;
    decltype(&::XSetIOErrorExitHandler) SetIOErrorExitHandler = nullptr;
    decltype(&::XGetDefault) GetDefault = nullptr;
    decltype(&::XInternAtom) InternAtom = nullptr;
    decltype(&::XCreateSimpleWindow) CreateSimpleWindow = nullptr;
    decltype(&::XDestroyWindow) DestroyWindow = nullptr;
    decltype(&::XSelectInput) SelectInput = nullptr;
    decltype(&::XSetWMProtocols) SetWMProtocols = nullptr;
    decltype(&::XSetWMNormalHints) SetWMNormalHints = nullptr;
    decltype(&::XSetClassHint) SetClassHint = nullptr;
    decltype(&::XChangeProperty) ChangeProperty = nullptr;
    decltype(&::XGetWindowProperty) GetWindowProperty = nullptr;
    decltype(&::XChangeWindowAttributes) ChangeWindowAttributes = nullptr;
    decltype(&::XMapRaised) MapRaised = nullptr;
    decltype(&::XWithdrawWindow) WithdrawWindow = nullptr;
    decltype(&::XIconifyWindow) IconifyWindow = nullptr;
    decltype(&::XSendEvent) SendEvent = nullptr;
    decltype(&::XPending) Pending = nullptr;
    decltype(&::XNextEvent) NextEvent = nullptr;
    decltype(&::XLookupKeysym) LookupKeysym = nullptr;
    decltype(&::XLookupString) LookupString = nullptr;
    decltype(&::XkbSetDetectableAutoRepeat) SetDetectableAutoRepeat = nullptr;
    decltype(&::XFlush) Flush = nullptr;
    decltype(&::XFree) Free = nullptr;
    decltype(&::XCreatePixmap) CreatePixmap = nullptr;
    decltype(&::XFreePixmap) FreePixmap = nullptr;
    decltype(&::XCreateGC) CreateGC = nullptr;
    decltype(&::XFreeGC) FreeGC = nullptr;
    decltype(&::XCreateImage) CreateImage = nullptr;
    decltype(&::XPutImage) PutImage = nullptr;
    decltype(&::XSetWindowBackgroundPixmap) SetWindowBackgroundPixmap = nullptr;
    decltype(&::XClearWindow) ClearWindow = nullptr;
};

/// The loaded library, or nullptr when `libX11.so.6` is missing or lacks one of the functions.
const X11Api* LoadX11();

} // namespace uz
