"""`tests/desktop.py` on Linux: a desktop nobody sees is an X server of the test's own (`Xvfb`).

The names and the behaviour are the ones of `tests/desktop.py`. A server without a window manager
has nobody to minimise a window, so `minimize` and `restore` unmap and map it themselves.
"""

from __future__ import annotations

import contextlib
import ctypes
import os
import shutil
import subprocess
import threading
import time
from collections.abc import Mapping, Sequence
from ctypes import POINTER, byref, c_char_p, c_int, c_long, c_ubyte, c_uint, c_ulong, c_void_p
from dataclasses import dataclass
from typing import IO, Any, ClassVar

import pytest

SUBSTRUCTURE_NOTIFY = 1 << 19
MAP_NOTIFY = 19
IS_VIEWABLE = 2
DesktopProcess = subprocess.Popen[bytes]


class _Attributes(ctypes.Structure):
    """`XWindowAttributes`."""

    _fields_: ClassVar[list[tuple[str, Any]]] = [
        *((name, c_int) for name in ("x", "y", "width", "height", "border_width", "depth")),
        ("visual", c_void_p),
        ("root", c_ulong),
        *((name, c_int) for name in ("window_class", "bit_gravity", "win_gravity", "backing")),
        ("backing_planes", c_ulong),
        ("backing_pixel", c_ulong),
        ("save_under", c_int),
        ("colormap", c_ulong),
        ("map_installed", c_int),
        ("map_state", c_int),
        *((name, c_long) for name in ("all_event_masks", "your_event_mask", "do_not_propagate")),
        ("override_redirect", c_int),
        ("screen", c_void_p),
    ]


class _Event(ctypes.Union):
    """`XEvent`: a `XMapEvent`, or a `XClientMessageEvent` of 32-bit data."""

    class _Map(ctypes.Structure):
        _fields_: ClassVar[list[tuple[str, Any]]] = [
            ("type", c_int),
            ("serial", c_ulong),
            ("send_event", c_int),
            ("display", c_void_p),
            ("event", c_ulong),
            ("window", c_ulong),
        ]

    class _Message(ctypes.Structure):
        _fields_: ClassVar[list[tuple[str, Any]]] = [
            ("type", c_int),
            ("serial", c_ulong),
            ("send_event", c_int),
            ("display", c_void_p),
            ("window", c_ulong),
            ("message_type", c_ulong),
            ("format", c_int),
            ("data", c_long * 5),
        ]

    _fields_: ClassVar[list[tuple[str, Any]]] = [
        ("type", c_int),
        ("map", _Map),
        ("message", _Message),
        ("pad", c_long * 24),
    ]


_ERROR_HANDLER = ctypes.CFUNCTYPE(c_int, c_void_p, c_void_p)
_ignore_errors = _ERROR_HANDLER(lambda *_: 0)  # a window may close between two calls


def _library() -> Any:
    x11 = ctypes.CDLL("libX11.so.6")
    x11.XInitThreads()
    x11.XOpenDisplay.restype = c_void_p
    x11.XOpenDisplay.argtypes = [c_char_p]
    x11.XDefaultRootWindow.restype = c_ulong
    x11.XInternAtom.restype = c_ulong
    x11.XInternAtom.argtypes = [c_void_p, c_char_p, c_int]
    functions: dict[str, list[Any]] = {
        "XCloseDisplay": [],
        "XDefaultRootWindow": [],
        "XPending": [],
        "XFlush": [],
        "XNextEvent": [POINTER(_Event)],
        "XSelectInput": [c_ulong, c_long],
        "XMapWindow": [c_ulong],
        "XUnmapWindow": [c_ulong],
        "XResizeWindow": [c_ulong, c_uint, c_uint],
        "XSendEvent": [c_ulong, c_int, c_long, POINTER(_Event)],
        "XGetWindowAttributes": [c_ulong, POINTER(_Attributes)],
        "XSync": [c_int],
    }
    for name, arguments in functions.items():
        getattr(x11, name).argtypes = [c_void_p, *arguments]
    x11.XFree.argtypes = [c_void_p]
    x11.XQueryTree.argtypes = [
        c_void_p,
        c_ulong,
        POINTER(c_ulong),
        POINTER(c_ulong),
        POINTER(POINTER(c_ulong)),
        POINTER(c_uint),
    ]
    x11.XGetWindowProperty.argtypes = [
        c_void_p,
        c_ulong,
        c_ulong,
        c_long,
        c_long,
        c_int,
        c_ulong,
        POINTER(c_ulong),
        POINTER(c_int),
        POINTER(c_ulong),
        POINTER(c_ulong),
        POINTER(POINTER(c_ubyte)),
    ]
    x11.XSetErrorHandler.argtypes = [_ERROR_HANDLER]
    x11.XSetErrorHandler(_ignore_errors)
    return x11


class Screen:
    """A connection to the X server `name`, or to the one of `DISPLAY`."""

    def __init__(self, name: str | None = None) -> None:
        self.x11 = _library()
        self.display = self.x11.XOpenDisplay(None if name is None else name.encode())
        if not self.display:
            raise OSError(f"no X server at {name or os.environ.get('DISPLAY')}")
        self.root = int(self.x11.XDefaultRootWindow(self.display))

    def property(self, hwnd: int, name: str) -> bytes:
        kind, size, count, after = c_ulong(), c_int(), c_ulong(), c_ulong()
        data = POINTER(c_ubyte)()
        atom = self.x11.XInternAtom(self.display, name.encode(), 0)
        self.x11.XGetWindowProperty(
            self.display,
            hwnd,
            atom,
            0,
            256,
            0,
            0,
            byref(kind),
            byref(size),
            byref(count),
            byref(after),
            byref(data),
        )
        if not data:
            return b""
        try:  # an item of 32 bits comes as a long
            return ctypes.string_at(data, count.value * (8 if size.value == 32 else 1))
        finally:
            self.x11.XFree(data)

    def pid(self, hwnd: int) -> int:
        return int.from_bytes(self.property(hwnd, "_NET_WM_PID")[:4], "little")

    def visible(self, hwnd: int) -> bool:
        attributes = _Attributes()
        found = self.x11.XGetWindowAttributes(self.display, hwnd, byref(attributes))
        return bool(found) and attributes.map_state == IS_VIEWABLE

    def windows(self, pid: int) -> list[tuple[int, str]]:
        root, parent, count = c_ulong(), c_ulong(), c_uint()
        children = POINTER(c_ulong)()
        found: list[tuple[int, str]] = []
        self.x11.XQueryTree(
            self.display, self.root, byref(root), byref(parent), byref(children), byref(count)
        )
        for hwnd in children[: count.value] if children else []:
            if self.pid(hwnd) == pid and self.visible(hwnd):
                title = self.property(hwnd, "_NET_WM_NAME") or self.property(hwnd, "WM_NAME")
                found.append((hwnd, title.decode("utf-8", "replace")))
        if children:
            self.x11.XFree(children)
        return found

    def close(self) -> None:
        if self.display:
            self.x11.XCloseDisplay(self.display)
            self.display = None


def visible_windows(pid: int, desktop: Screen | None = None) -> list[tuple[int, str]]:
    """The visible top-level windows of process `pid` with their titles, on `desktop` or on the
    screen of `DISPLAY`."""
    if desktop is not None:
        return desktop.windows(pid)
    screen = Screen()
    try:
        return screen.windows(pid)
    finally:
        screen.close()


class PrivateDesktop:
    """A desktop nobody sees, for the processes of a test that must open a real window."""

    def __init__(self) -> None:
        if shutil.which("Xvfb") is None:
            pytest.skip("Xvfb is not on PATH; a window would open on the user's desktop")
        read, write = os.pipe()
        self._server = subprocess.Popen(
            ["Xvfb", "-displayfd", str(write), "-screen", "0", "1920x1200x24", "-nolisten", "tcp"],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            pass_fds=(write,),
        )
        os.close(write)
        with os.fdopen(read) as number:
            self.name = f":{number.readline().strip()}"
        self.handle = Screen(self.name)
        self.processes: list[DesktopProcess] = []

    def spawn(
        self,
        argv: Sequence[str],
        *,
        output: IO[bytes] | None = None,
        capture: bool = False,
        env: Mapping[str, str] | None = None,
    ) -> DesktopProcess:
        """Starts `argv` on this desktop: stdin is the null device; stdout and stderr go to `output`
        (an open file the caller keeps), or to pipes `communicate` reads with `capture`, or to the
        null device. `env` defaults to this process's environment."""
        variables = dict(os.environ if env is None else env) | {"DISPLAY": self.name}
        variables.pop("WAYLAND_DISPLAY", None)
        target: Any = subprocess.PIPE if capture else output or subprocess.DEVNULL
        process = subprocess.Popen(
            list(argv), stdin=subprocess.DEVNULL, stdout=target, stderr=target, env=variables
        )
        self.processes.append(process)
        return process

    def windows(self, pid: int) -> list[tuple[int, str]]:
        """The visible top-level windows of process `pid` on this desktop, with their titles."""
        return self.handle.windows(pid)

    def minimize(self, hwnd: int) -> None:
        self.handle.x11.XUnmapWindow(self.handle.display, hwnd)
        self.handle.x11.XSync(self.handle.display, 0)

    def restore(self, hwnd: int) -> None:
        self.handle.x11.XMapWindow(self.handle.display, hwnd)
        self.handle.x11.XSync(self.handle.display, 0)

    def resize(self, hwnd: int, width: int, height: int) -> None:
        self.handle.x11.XResizeWindow(self.handle.display, hwnd, width, height)
        self.handle.x11.XSync(self.handle.display, 0)

    def ask_to_close(self, hwnd: int) -> None:
        """What a window manager sends when the user closes the window (`WM_DELETE_WINDOW`)."""
        atom = self.handle.x11.XInternAtom
        event = _Event()
        event.message.type = 33  # ClientMessage
        event.message.window = hwnd
        event.message.message_type = atom(self.handle.display, b"WM_PROTOCOLS", 0)
        event.message.format = 32
        event.message.data[0] = atom(self.handle.display, b"WM_DELETE_WINDOW", 0)
        self.handle.x11.XSendEvent(self.handle.display, hwnd, 0, 0, byref(event))
        self.handle.x11.XSync(self.handle.display, 0)

    def close(self) -> None:
        """Ends what is still running on it, then closes it."""
        for process in self.processes:
            process.kill()
            with contextlib.suppress(subprocess.TimeoutExpired):
                process.wait(30)
        self.handle.close()
        self._server.terminate()
        self._server.wait(30)


@dataclass(frozen=True)
class Shown:
    """A top-level window shown while a `WindowRecorder` recorded."""

    pid: int
    hwnd: int
    window_class: str
    title: str


class WindowRecorder:
    """Records every top-level window shown on `desktop` (a `Screen`; the one of `DISPLAY` when
    None, where nothing is shown without an X server) from `start` to `stop`."""

    def __init__(self, desktop: Screen | None = None) -> None:
        self.desktop = desktop
        self.shown: list[Shown] = []
        self._ready = threading.Event()
        self._ending = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> WindowRecorder:
        if self.desktop is not None or os.environ.get("DISPLAY"):
            self._thread.start()
            assert self._ready.wait(30), "the X server did not answer"
        return self

    def stop(self) -> list[Shown]:
        time.sleep(0.5)  # events already on their way are read before the loop ends
        self._ending.set()
        if self._thread.is_alive():
            self._thread.join(30)
        return self.shown

    def of(self, pids: set[int]) -> list[Shown]:
        return [shown for shown in self.shown if shown.pid in pids]

    def _run(self) -> None:
        screen = self.desktop or Screen()
        screen.x11.XSelectInput(screen.display, screen.root, SUBSTRUCTURE_NOTIFY)
        screen.x11.XSync(screen.display, 0)
        self._ready.set()
        event = _Event()
        while not self._ending.is_set():
            while screen.x11.XPending(screen.display):
                screen.x11.XNextEvent(screen.display, byref(event))
                if event.type == MAP_NOTIFY:
                    self._add(screen, int(event.map.window))
            time.sleep(0.01)
        if self.desktop is None:
            screen.close()

    def _add(self, screen: Screen, hwnd: int) -> None:
        window_class = screen.property(hwnd, "WM_CLASS").split(b"\0")[0]
        title = screen.property(hwnd, "_NET_WM_NAME") or screen.property(hwnd, "WM_NAME")
        self.shown.append(
            Shown(
                screen.pid(hwnd),
                hwnd,
                window_class.decode("utf-8", "replace"),
                title.decode("utf-8", "replace"),
            )
        )
