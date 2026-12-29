"""The engine vkm drives, as the engine.json its build wrote describes it."""

from __future__ import annotations

import functools
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from .shell import die


# The folder vkm.py is in: tools/ in the engine's tree, and the programs' folder in an SDK.
TOOL_DIR = Path(__file__).resolve().parent.parent

# The file every build of the engine writes beside its programs to describe itself (docs/tools/building.md). The name is stated only here, and the build reads it (cmake/stated.cmake).
ENGINE_FILE = "engine.json"

# The programs of the primary build and the tree of vkm's own shipping engine, from the engine's root. CMakeLists.txt states the first as _vkm_primary_tree and CMAKE_RUNTIME_OUTPUT_DIRECTORY, and tests/cli checks that they agree.
PRIMARY_PROGRAMS = Path("build/bin")
SHIPPING_TREE = "build-shipping"


class Engine:
    """One build of the engine, as described by the engine.json beside its programs."""

    def __init__(self, file: Path):
        self.file = file
        self.dir = file.parent
        try:
            said = json.loads(file.read_text(encoding="utf-8"))
        except OSError as e:
            die(f"cannot read {file} ({e.strerror}); build the engine again, or reinstall the SDK")
        except ValueError as e:
            die(f"{file} is not JSON ({e}); build the engine again, or reinstall the SDK")
        if not isinstance(said, dict):
            die(f"{file} holds no object; build the engine again, or reinstall the SDK")
        self.said = said

    def value(self, key: str):
        """Return what engine.json says of `key`. Stop with a message when it says nothing."""
        if key not in self.said:
            die(f"{self.file} says nothing of '{key}'; build the engine again, or reinstall the SDK")
        return self.said[key]

    def folder(self, key: str) -> Path:
        """Return the path that engine.json gives as `key`, resolved from the file's folder."""
        return (self.dir / self.value(key)).resolve()

    @property
    def name(self) -> str:
        """The name of the product, which its CMake package and its license file have too."""
        return self.value("name")

    @property
    def version(self) -> str:
        """The engine's full version. A project made for this engine names it."""
        return self.value("version")

    @property
    def engine(self) -> Path:
        """The engine's folder, with its shaders and assets. In a source tree it holds the sources too."""
        return self.folder("engine")

    @property
    def templates(self) -> Path:
        return self.folder("templates")

    @property
    def examples(self) -> Path:
        return self.folder("examples")

    @property
    def package(self) -> Path:
        """The CMake package a module builds against."""
        return self.folder("package")

    @property
    def licenses(self) -> Path:
        """The folder with the license of everything built into the engine. The engine's own is `<name>.txt`."""
        return self.folder("licenses")

    @property
    def tree(self) -> bool:
        """Whether this is a build of the engine's source tree, the only kind vkm can build a shipping engine from."""
        return bool(self.value("tree"))

    @property
    def shipping_engine(self) -> Path | None:
        """The folder of the shipping engine that an SDK carries, or None when it carries none."""
        return self.folder("shippingEngine") if "shippingEngine" in self.said else None

    @property
    def hosts(self) -> dict[str, str]:
        """The file name of each program in this build's folder, by its role: runtime, server, cook, editor."""
        return self.value("hosts")

    @property
    def module(self) -> str:
        """The file name of a project's gameplay module, which a host loads."""
        return self.value("module")

    @property
    def module_stamp(self) -> str:
        """The file name of what a module's build writes beside it last: the names of the game's own shared libraries, one a line."""
        return self.value("moduleStamp")

    @property
    def build_type(self) -> str:
        """The configuration the engine was built in. Empty for a multi-config generator."""
        return self.value("buildType")

    @property
    def shipping(self) -> bool:
        """Whether this is a shipping engine (VKM_SHIPPING), the kind a game is packaged on."""
        return bool(self.value("shipping"))

    @property
    def asserts(self) -> bool:
        """Whether VKM_ASSERT runs in this build."""
        return bool(self.value("asserts"))

    @property
    def profiler(self) -> bool:
        """Whether Tracy is compiled into this build."""
        return bool(self.value("profiler"))

    @property
    def pinned(self) -> bool:
        """Whether the engine was built with the pinned compiler. A module must then use it too."""
        return bool(self.value("pinned"))

    @property
    def compiler(self) -> str:
        """The C++ compiler the engine was built with. A module must use the same one."""
        return self.value("compiler")["path"]

    @property
    def compiler_id(self) -> str:
        """CMake's name for that compiler, such as GNU or Clang."""
        return self.value("compiler")["id"]

    def host(self, role: str) -> Path:
        """Return the path of the program with `role` in this build. Stop with a message when there is none."""
        file = self.hosts.get(role)
        if not file:
            die(f"{self.file} names no {role} program, only: {', '.join(self.hosts) or 'none'}")
        found = self.dir / file
        if not found.is_file():
            die(f"{found}, this engine's {role}, is not there; build the engine, or reinstall the SDK")
        return found


def development_file() -> Path | None:
    """Return the path of the development engine's engine.json, beside vkm.py in an SDK and in the primary build in the engine's tree, or None before the engine is built."""
    return next((f for f in (TOOL_DIR / ENGINE_FILE, TOOL_DIR.parent / PRIMARY_PROGRAMS / ENGINE_FILE) if f.is_file()), None)


@functools.lru_cache(maxsize=None)
def development() -> Engine:
    """Return the development engine, which every command runs on except `package` and `bench`."""
    file = development_file()
    if not file:
        die(
            f"no engine here: no {ENGINE_FILE} beside {TOOL_DIR / 'vkm.py'}, as an SDK has, nor in "
            f"{TOOL_DIR.parent / PRIMARY_PROGRAMS}, as the engine's tree has once built. Build the engine, or reinstall the SDK."
        )
    return Engine(file)


def shipping_tree(dev: Engine) -> Path:
    """Return where vkm builds the shipping engine from the source tree that `dev` was built from."""
    return dev.engine / SHIPPING_TREE


def shipping(dev: Engine) -> Engine | None:
    """Return the shipping engine that goes with `dev`, or None when there is none yet."""
    if dev.tree:
        file = shipping_tree(dev) / PRIMARY_PROGRAMS.name / ENGINE_FILE
    elif dev.shipping_engine:
        file = dev.shipping_engine / ENGINE_FILE
    else:
        return None
    return Engine(file) if file.is_file() else None


def temp_dir_set():
    """Set TMP and TEMP on Windows when they name no directory, because GCC then falls back to the Windows directory and every compile fails."""
    if os.name != "nt":
        return
    fallback = Path(os.environ.get("LOCALAPPDATA", "")) / "Temp"
    usable = str(fallback) if os.environ.get("LOCALAPPDATA") and fallback.is_dir() else tempfile.gettempdir()
    for var in ("TMP", "TEMP"):
        if not os.path.isdir(os.environ.get(var, "")):
            os.environ[var] = usable


def native_python_on_windows():
    """Start again under a Windows Python when MSYS2's POSIX Python, which spells paths as /d/..., started this tool."""
    if sys.platform not in ("cygwin", "msys"):
        return

    def cygpath(flag: str, p: str) -> str:
        """Return `p` as the other system spells it, or unchanged when cygpath cannot say."""
        try:
            done = subprocess.run(["cygpath", flag, p], stdout=subprocess.PIPE, encoding="utf-8", errors="replace")
        except OSError:
            return p
        return done.stdout.strip() if done.returncode == 0 and done.stdout.strip() else p

    # The Python the installer puts into an SDK, and then one beside the compiler that built the engine.
    candidates = [[str(TOOL_DIR.parent / "python" / "python.exe")]]
    if development_file():
        bindir = Path(cygpath("-u", development().compiler)).parent
        candidates += [[str(bindir / "python3.exe")], [str(bindir / "python.exe")]]
    if py := shutil.which("py"):
        candidates.append([py, "-3"])

    # A Windows program cannot read /d/..., but a relative path reads the same either way.
    argv = [cygpath("-w", a) if a.startswith("/") and Path(a).exists() else a for a in sys.argv[1:]]
    for interpreter in candidates:
        if Path(interpreter[0]).is_file():
            os.execv(interpreter[0], [*interpreter, cygpath("-w", str(TOOL_DIR / "vkm.py")), *argv])

    die(
        f"this is MSYS's own Python ({sys.executable}), which cannot drive Windows programs.\n"
        f"     Install a Windows one beside the engine's compiler - in an MSYS2 shell,\n"
        f"     `pacman -S mingw-w64-ucrt-x86_64-python` - or from python.org, and vkm uses it."
    )
