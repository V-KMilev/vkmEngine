"""Run commands, and talk to the person at the terminal. stdout holds only a command's result, and everything else goes to stderr."""

from __future__ import annotations

import contextlib
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import time
from pathlib import Path


def die(msg: str):
    print(f"vkm: {msg}", file=sys.stderr)
    sys.exit(1)


def say(msg: str):
    """Say what vkm is doing, in vkm's name."""
    note(f"vkm: {msg}")


def note(msg: str, end: str = "\n"):
    """Write `msg` unchanged to stderr. With another `end`, the next note can write over this line."""
    print(msg, end=end, file=sys.stderr, flush=True)


# Set by -v. Every command that is run is then printed, with all of its output.
VERBOSE = False


def typed(word) -> str:
    """Return `word` as a person would type it, in quotes unless it is a plain word to the system's shell, so a name like "My Game" or "R&D" can be pasted."""
    if os.name != "nt":
        return shlex.quote(str(word))
    return str(word) if re.fullmatch(r"[\w.:/\\=+-]+", str(word)) else f'"{word}"'


def show(cmd):
    """Print a command as a person would type it."""
    note("+ " + " ".join(map(typed, cmd)))


# The name of the event that asks one of the engine's programs to stop on Windows, up to the program's id. The engine's own is in stopEventName (modules/vkmPlatform/vkm_platform/detail/stop_event.h), and tests/cli compares the two.
STOP_EVENT = "Local\\vkm-stop-"


def set_stop_event(pid: int) -> bool:
    """Set the event by which the program `pid` is asked to stop on Windows. Return False when it listens for none."""
    import ctypes
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32")
    kernel.OpenEventW.restype = wintypes.HANDLE
    kernel.OpenEventW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.SetEvent.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]

    EVENT_MODIFY_STATE = 2
    event = kernel.OpenEventW(EVENT_MODIFY_STATE, False, f"{STOP_EVENT}{pid}")
    if not event:
        return False
    asked = kernel.SetEvent(event)
    kernel.CloseHandle(event)
    return bool(asked)


def listen_for_stop():
    """Take a stop from the editor for a Ctrl+C from here on. Windows has no SIGTERM, and the editor ends a program there at once unless it listens for its event."""
    if os.name != "nt":
        return
    import _thread
    import ctypes
    import threading
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateEventW.restype = wintypes.HANDLE
    kernel.CreateEventW.argtypes = [wintypes.LPVOID, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]

    INFINITE, WAIT_OBJECT_0 = 0xFFFFFFFF, 0
    event = kernel.CreateEventW(None, True, False, f"{STOP_EVENT}{os.getpid()}")
    if not event:
        return note("vkm: Windows gave no event to listen for a stop with, so Stop in the editor ends this at once and nothing is cleaned up")

    def hear():
        if kernel.WaitForSingleObject(event, INFINITE) == WAIT_OBJECT_0:
            _thread.interrupt_main()

    threading.Thread(target=hear, daemon=True).start()


# How long, in seconds, a program that was asked to stop may take before it is ended.
STOP_TIMEOUT = 5


def stop(*children: subprocess.Popen):
    """Ask the programs that still run to stop, in the order given, and end one that takes longer than STOP_TIMEOUT. Windows has no SIGTERM, so there the engine's programs are asked by their event, and any other is ended at once."""
    for child in children:
        if os.name != "nt" or not set_stop_event(child.pid):
            child.terminate()
    for child in children:
        try:
            child.wait(timeout=STOP_TIMEOUT)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


# How often, in seconds, a program that runs is looked at.
LOOK_EVERY = 0.2


def wait(child: subprocess.Popen) -> int:
    """Wait for a program to end, and return its code. Many short waits, because on Windows one hears of Ctrl+C only once it is over."""
    while True:
        try:
            return child.wait(timeout=LOOK_EVERY)
        except subprocess.TimeoutExpired:
            pass


def run(cmd, **kw) -> int:
    """Run a command with its output on stderr, unless `kw` names another `stdout`, and stop it when vkm is stopped meanwhile. Say so when it fails."""
    if VERBOSE:
        show(cmd)
    child = subprocess.Popen([str(c) for c in cmd], **{"stdout": sys.stderr, **kw})
    try:
        rc = wait(child)
    finally:
        stop(child)
    if rc and not VERBOSE:
        say(f"{Path(str(cmd[0])).name} exited with code {rc}:")
        show(cmd)
    return rc


def capture(cmd, **kw) -> tuple[int, str]:
    """Run a command and return its exit code and its output."""
    if VERBOSE:
        show(cmd)
    done = subprocess.run(
        [str(c) for c in cmd],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        encoding="utf-8",
        errors="replace",
        **kw
    )
    return done.returncode, done.stdout


EXE = ".exe" if os.name == "nt" else ""


def program(name: str) -> str | None:
    """Return the path of the program called `name` on PATH. On Windows that is name.exe, because a bare name may be a shell script, as llvm-mingw's objdump is."""
    return shutil.which(name + ".exe" if os.name == "nt" else name)


def platform_tag() -> str:
    """Return the system a package made here runs on, such as linux-x64 or windows-x64."""
    system = "windows" if os.name == "nt" else re.sub(r"\d+$", "", sys.platform)
    machine = platform.machine().lower()
    arch = {"x86_64": "x64", "amd64": "x64"}.get(machine, machine)
    return f"{system}-{arch}"


def size_of(path: Path) -> int:
    if path.is_file():
        return path.stat().st_size
    return sum(f.stat().st_size for f in path.rglob("*") if f.is_file() and not f.is_symlink())


def megabytes(n: int) -> str:
    return f"{n / 1e6:.1f} MB"


@contextlib.contextmanager
def step(label: str, *measured: Path):
    """Print a step of the packaging, how long it took, and the size of the `measured` paths that exist."""
    start = time.monotonic()
    note(f"  {label} ...", end="")
    yield
    there = [m for m in measured if m.exists()]
    size = f", {megabytes(sum(size_of(m) for m in there))}" if there else ""
    note(f" {time.monotonic() - start:.1f} s{size}")
