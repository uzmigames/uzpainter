"""Where a program spends its time, and its peak memory: the stacks of its threads, sampled, with
the names of the PDB beside the executable. Windows only; needs no administrator.

    python -m tools.profile_process --out profile.json -- UzPainter.exe run export.py

Each sample stops one thread while its registers and stack are read. A thread that waits in the
kernel counts as waiting and is left out of the shares."""

from __future__ import annotations

import argparse
import ctypes
import json
import subprocess
import sys
import time
from collections import Counter
from ctypes import wintypes as w
from pathlib import Path
from typing import Any, ClassVar

K = ctypes.WinDLL("kernel32", use_last_error=True)
D = ctypes.WinDLL("dbghelp", use_last_error=True)
P = ctypes.WinDLL("psapi", use_last_error=True)
CONTEXT_FULL = 0x10000B
AMD64 = 0x8664


class ThreadEntry(ctypes.Structure):
    _fields_: ClassVar[Any] = [
        ("size", w.DWORD),
        ("usage", w.DWORD),
        ("thread", w.DWORD),
        ("process", w.DWORD),
    ] + [(name, w.LONG) for name in ("base", "delta", "flags")]


class Address(ctypes.Structure):
    _fields_: ClassVar[Any] = [("offset", ctypes.c_uint64), ("segment", w.WORD), ("mode", w.DWORD)]


class Frame(ctypes.Structure):
    _fields_: ClassVar[Any] = [
        (name, Address) for name in ("pc", "ret", "frame", "stack", "store")
    ] + [
        ("table", ctypes.c_void_p),
        ("params", ctypes.c_uint64 * 4),
        ("far", w.BOOL),
        ("virtual", w.BOOL),
        ("reserved", ctypes.c_uint64 * 3),
        ("help", ctypes.c_uint64 * 32),
    ]


class Symbol(ctypes.Structure):
    _fields_: ClassVar[Any] = [
        ("size", w.ULONG),
        ("type", w.ULONG),
        ("reserved", ctypes.c_uint64 * 2),
        ("index", w.ULONG),
        ("length", w.ULONG),
        ("module", ctypes.c_uint64),
        ("flags", w.ULONG),
        ("value", ctypes.c_uint64),
        ("address", ctypes.c_uint64),
        ("register", w.ULONG),
        ("scope", w.ULONG),
        ("tag", w.ULONG),
        ("name_length", w.ULONG),
        ("max_name", w.ULONG),
        ("name", ctypes.c_char * 1024),
    ]


class Counters(ctypes.Structure):
    _fields_: ClassVar[Any] = [("size", w.DWORD), ("faults", w.DWORD)] + [
        (name, ctypes.c_size_t)
        for name in ("peak_set", "set", "q0", "q1", "q2", "q3", "committed", "peak_committed")
    ]


RESULTS: tuple[tuple[Any, Any], ...] = (
    (K.OpenThread, w.HANDLE),
    (K.CreateToolhelp32Snapshot, w.HANDLE),
    (K.GetModuleHandleW, w.HMODULE),
)
for function, result in RESULTS:
    function.restype = result
D.SymFunctionTableAccess64.argtypes = [w.HANDLE, ctypes.c_uint64]
D.SymFunctionTableAccess64.restype = ctypes.c_void_p
D.SymGetModuleBase64.argtypes = [w.HANDLE, ctypes.c_uint64]
D.SymGetModuleBase64.restype = ctypes.c_uint64
D.SymFromAddr.argtypes = [
    w.HANDLE,
    ctypes.c_uint64,
    ctypes.POINTER(ctypes.c_uint64),
    ctypes.POINTER(Symbol),
]
D.StackWalk64.argtypes = [
    w.DWORD,
    w.HANDLE,
    w.HANDLE,
    ctypes.POINTER(Frame),
    *[ctypes.c_void_p] * 5,
]
K.CloseHandle.argtypes = [w.HANDLE]
K.SuspendThread.argtypes = K.ResumeThread.argtypes = [w.HANDLE]
K.GetThreadContext.argtypes = [w.HANDLE, ctypes.c_void_p]
K.Thread32First.argtypes = K.Thread32Next.argtypes = [w.HANDLE, ctypes.POINTER(ThreadEntry)]
P.GetProcessMemoryInfo.argtypes = [w.HANDLE, ctypes.POINTER(Counters), w.DWORD]


def threads(pid: int) -> list[int]:
    """The ids of the threads of `pid`."""
    snapshot = K.CreateToolhelp32Snapshot(4, 0)
    entry = ThreadEntry(size=ctypes.sizeof(ThreadEntry))
    found = []
    more = K.Thread32First(snapshot, ctypes.byref(entry))
    while more:
        if entry.process == pid:
            found.append(entry.thread)
        more = K.Thread32Next(snapshot, ctypes.byref(entry))
    K.CloseHandle(snapshot)
    return found


def stack_of(process: int, thread_id: int, depth: int = 48) -> list[int]:
    """The addresses on the stack of a thread, innermost first; empty when it cannot be read."""
    thread = K.OpenThread(0x5A, False, thread_id)
    if not thread:
        return []
    buffer = ctypes.create_string_buffer(1232 + 16)
    context = (ctypes.addressof(buffer) + 15) & ~15
    ctypes.c_uint32.from_address(context + 0x30).value = CONTEXT_FULL
    out: list[int] = []
    if K.SuspendThread(thread) != 0xFFFFFFFF:
        try:
            if K.GetThreadContext(thread, context):

                def read(offset: int) -> int:
                    return int(ctypes.c_uint64.from_address(context + offset).value)

                frame = Frame()
                for part, offset in ((frame.pc, 0xF8), (frame.stack, 0x98), (frame.frame, 0xA0)):
                    part.offset, part.mode = read(offset), 3
                table = ctypes.cast(D.SymFunctionTableAccess64, ctypes.c_void_p)
                base = ctypes.cast(D.SymGetModuleBase64, ctypes.c_void_p)
                while (
                    len(out) < depth
                    and D.StackWalk64(
                        AMD64,
                        process,
                        thread,
                        ctypes.byref(frame),
                        context,
                        None,
                        table,
                        base,
                        None,
                    )
                    and frame.pc.offset
                ):
                    out.append(frame.pc.offset)
        finally:
            K.ResumeThread(thread)
    K.CloseHandle(thread)
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0] if __doc__ else None)
    parser.add_argument("--out", type=Path, required=True, help="the JSON report")
    parser.add_argument("--every", type=float, default=0.25, help="seconds between samples")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    given = parser.parse_args()
    command = given.command[1:] if given.command[:1] == ["--"] else given.command
    started = time.perf_counter()
    child = subprocess.Popen(command)
    symbols = ctypes.create_string_buffer(str(Path(command[0]).resolve().parent).encode("mbcs"))
    process = int(child._handle)  # type: ignore[attr-defined]
    D.SymSetOptions(0x2 | 0x4 | 0x10)
    ready = False
    names: dict[int, str] = {}

    def name(address: int) -> str:
        if address not in names:
            symbol = Symbol(size=88, max_name=1023)
            offset = ctypes.c_uint64()
            known = D.SymFromAddr(process, address, ctypes.byref(offset), ctypes.byref(symbol))
            names[address] = symbol.name.decode("utf-8", "replace") if known else "?"
        return names[address]

    own: Counter[str] = Counter()
    under: Counter[str] = Counter()
    line: list[dict[str, Any]] = []
    memory = Counters(size=ctypes.sizeof(Counters))
    while child.poll() is None:
        time.sleep(given.every)
        if P.GetProcessMemoryInfo(process, ctypes.byref(memory), memory.size):
            line.append({"at": round(time.perf_counter() - started, 1), "mb": memory.set >> 20})
        if not ready:
            ready = bool(D.SymInitialize(w.HANDLE(process), symbols, True))
            continue
        busy = 0
        seen: Counter[str] = Counter()
        for thread_id in threads(child.pid):
            stack = [name(address) for address in stack_of(process, thread_id)]
            if not stack or stack[0].startswith(("Nt", "Zw")):
                continue
            busy += 1
            own[stack[0]] += 1
            under.update(set(stack))
            seen.update(set(stack))
        if line:
            line[-1] |= {"busy": busy, "in": [n for n, _ in seen.most_common(6)]}
    times = [w.FILETIME() for _ in range(4)]
    K.GetProcessTimes(w.HANDLE(process), *map(ctypes.byref, times))
    processor = sum((t.dwHighDateTime << 32 | t.dwLowDateTime) / 1e7 for t in times[2:])
    samples = max(sum(own.values()), 1)

    def share(counts: Counter[str]) -> dict[str, float]:
        return {n: round(c / samples, 4) for n, c in counts.most_common(60)}

    report = {
        "seconds": round(time.perf_counter() - started, 1),
        "processor_seconds": round(processor, 1),
        "exit_code": child.returncode,
        "peak_mb": memory.peak_set >> 20,
        "peak_committed_mb": memory.peak_committed >> 20,
        "samples": samples,
        "own": share(own),
        "under": share(under),
        "line": line,
    }
    given.out.write_text(json.dumps(report, indent=1), encoding="utf-8")
    print(
        json.dumps(
            {
                key: report[key]
                for key in ("seconds", "processor_seconds", "exit_code", "peak_mb", "samples")
            }
        )
    )
    return child.returncode


if __name__ == "__main__":
    sys.exit(main())
