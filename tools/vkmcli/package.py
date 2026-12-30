"""Put together the game that a player gets."""

from __future__ import annotations

import json
import os
import re
import shutil
import struct
import sys
import time
from dataclasses import dataclass
from pathlib import Path

from .build import build_module, build_shipping_engine, cook, module_file, module_libraries
from .engine import ENGINE_FILE, Engine, development, shipping
from .project import Project, describe
from .shell import EXE, capture, die, megabytes, note, platform_tag, program, say, size_of, step, typed


def binaries(folder: Path) -> list[Path]:
    """Return each program and library in `folder` once. The links of a versioned library lead to one file."""
    found = []
    for f in sorted(folder.iterdir()):
        if f.is_symlink() or not f.is_file():
            continue
        with f.open("rb") as stream:
            magic = stream.read(4)
        if magic == b"\x7fELF" or magic[:2] == b"MZ":
            found.append(f)
    return found


def borrowed_libraries(bindir: Path) -> list[str]:
    """Return each library that a binary in the package's folder `bindir` loads and that neither the package nor the system has. Empty where no check can run."""
    if sys.platform.startswith("linux"):
        return borrowed_on_linux(bindir)
    if os.name == "nt":
        return borrowed_on_windows(bindir)
    return []


# What every player's Linux has: the kernel's own library, the loader, the parts of the GNU C library, and the compiler's runtime. The package carries that last one too, unless the system's own compiler built the engine (cmake/compiler_runtime.cmake).
LINUX_LIBRARIES = {
    "linux-vdso", "ld-linux-x86-64",
    "libc", "libm", "libmvec", "libdl", "libpthread", "librt", "libresolv", "libutil", "libanl",
    "libstdc++", "libgcc_s"
}


def borrowed_on_linux(bindir: Path) -> list[str]:
    """Return each library that a binary in the package loads from outside it, or does not find, as ldd reports it, without LINUX_LIBRARIES."""
    ldd = program("ldd")
    if not ldd:
        return []
    here = bindir.resolve()
    # The game's module finds the engine's libraries through the program that loads it, so ldd is told to look in this folder. It gets no path, because LD_LIBRARY_PATH splits one at a colon.
    env = {**os.environ, "LD_LIBRARY_PATH": ".", "LD_PRELOAD": ""}

    bad = []
    for binary in binaries(here):
        rc, out = capture([ldd, f"./{binary.name}"], cwd=here, env=env)
        if rc:
            die(f"ldd could not read {binary.name}:\n{out}")
        # A line is "name => /path/to/library (0x...)", "name => not found", or "/path/to/library (0x...)" for a library that is asked for by its path, as the loader itself is.
        for library, found in re.findall(r"^\s*(?:(.+?) => )?(.+?)(?: \(0x[0-9a-fA-F]+\))?$", out, re.MULTILINE):
            name = Path(library or found).name
            carried = found != "not found" and (here / found).parent == here
            if not carried and name.partition(".so")[0] not in LINUX_LIBRARIES:
                bad.append(f"{binary.name} -> {name} ({found})")
    return bad


# Microsoft's C++ runtime. Windows does not bring it, though a developer's own System32 has it.
VISUAL_CPP_RUNTIME = re.compile(r"(msvc[pr]\d|vcruntime|vccorlib|vcomp|concrt|mfc\d{3})", re.IGNORECASE)


def borrowed_on_windows(bindir: Path) -> list[str]:
    """Return each DLL that a binary in the package imports and that neither the package nor Windows has. MSYS2's ldd would start each binary, so the imports are read with objdump or llvm-objdump."""
    objdump = program("objdump") or program("llvm-objdump")
    if not objdump:
        return []
    system = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32"
    carried = {f.name.lower() for f in bindir.iterdir()}

    bad = []
    for binary in binaries(bindir):
        rc, out = capture([objdump, "-p", binary])
        for dll in re.findall(r"DLL Name:\s*(\S+)", out) if rc == 0 else []:
            # Windows resolves the API sets itself.
            if dll.lower() in carried or dll.lower().startswith(("api-ms-", "ext-ms-")):
                continue
            if VISUAL_CPP_RUNTIME.match(dll) or not (system / dll).exists():
                bad.append(f"{binary.name} -> {dll}")
    return bad


def split_debug_info(bindir: Path, symbols: Path) -> bool:
    """Move each binary's debug info into `symbols` and link it from the binary. Return False when there is no objcopy."""
    objcopy = program("objcopy")
    if not objcopy:
        return False
    symbols.mkdir(parents=True)

    for f in binaries(bindir):
        debug = symbols / (f.name + ".debug")
        for cmd in (
            [objcopy, "--only-keep-debug", f, debug],
            [objcopy, "--strip-debug", f"--add-gnu-debuglink={debug}", f],
        ):
            rc, out = capture(cmd)
            if rc:
                die(f"objcopy could not split the debug info out of {f.name}:\n{out}")
    return True


# The most that an executable's icon can hold. It is Project::MAX_ICON_SIDE in src/engine/io/project/project.h.
MAX_ICON_SIDE = 256


def png_size(data: bytes) -> tuple[int, int] | None:
    """Return a PNG's width and height from its header, or None when `data` is not a PNG."""
    if len(data) < 24 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", data[16:24])


def group_icon(png: bytes, width: int, height: int) -> bytes:
    """Return an RT_GROUP_ICON that names one PNG image, resource 1. A side of 256 is written as 0."""
    header = struct.pack("<HHH", 0, 1, 1)
    entry = struct.pack("<BBBBHHIH", width % 256, height % 256, 0, 0, 1, 32, len(png), 1)
    return header + entry


def version_resource(name: str, version: str, filename: str) -> bytes:
    """Return an RT_VERSION block with the game's name and version. Task Manager, the taskbar and "Open with" show the description, so that is the name too.

    The block is a VS_VERSIONINFO tree. Each node holds its lengths, its type, its key, its value and its children, with each part padded to four bytes.
    """
    def pad(data: bytes) -> bytes:
        return data + b"\0" * (-len(data) % 4)

    def node(key: str, value: bytes = b"", value_length: int = 0, text: bool = False, children=()) -> bytes:
        body = pad(struct.pack("<HHH", 0, value_length, 1 if text else 0) + (key + "\0").encode("utf-16-le"))
        body = pad(body + value) if value else body
        for child in children:
            body = pad(body) + child
        return struct.pack("<H", len(body)) + body[2:]

    def string(key: str, text: str) -> bytes:
        return node(key, (text + "\0").encode("utf-16-le"), len(text) + 1, text=True)

    numbers = [int(n) if n.isdigit() else 0 for n in re.split(r"[.\-+]", version)[:4]]
    numbers += [0] * (4 - len(numbers))
    high, low = (numbers[0] << 16) | numbers[1], (numbers[2] << 16) | numbers[3]
    # The signature, the struct's version, the file's version, the product's version, the flag mask, the flags, the system (Windows NT), the type (an application), and no subtype or date.
    fixed = struct.pack("<13I", 0xFEEF04BD, 0x00010000, high, low, high, low, 0x3F, 0, 0x40004, 1, 0, 0, 0)

    table = node("040904B0", text=True, children=[
        string("FileDescription", name),
        string("FileVersion", version),
        string("InternalName", name),
        string("OriginalFilename", filename),
        string("ProductName", name),
        string("ProductVersion", version),
    ])
    translation = node("Translation", struct.pack("<HH", 0x0409, 0x04B0), 4)
    strings = node("StringFileInfo", text=True, children=[table])
    variables = node("VarFileInfo", text=True, children=[translation])
    return node("VS_VERSION_INFO", fixed, len(fixed), children=[strings, variables])


def stamp_windows_exe(exe: Path, name: str, version: str, icon: Path | None) -> str | None:
    """Write the game's name, version and icon into a packaged executable's resources. Return why that failed, or None."""
    import ctypes
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.BeginUpdateResourceW.restype = wintypes.HANDLE
    kernel.BeginUpdateResourceW.argtypes = [wintypes.LPCWSTR, wintypes.BOOL]
    kernel.UpdateResourceW.restype = wintypes.BOOL
    kernel.UpdateResourceW.argtypes = [
        wintypes.HANDLE,
        ctypes.c_void_p,
        ctypes.c_void_p,
        wintypes.WORD,
        ctypes.c_char_p,
        wintypes.DWORD
    ]
    kernel.EndUpdateResourceW.restype = wintypes.BOOL
    kernel.EndUpdateResourceW.argtypes = [wintypes.HANDLE, wintypes.BOOL]

    RT_ICON, RT_GROUP_ICON, RT_VERSION = 3, 14, 16
    US_ENGLISH, NEUTRAL = 0x0409, 0
    blocks = [(RT_VERSION, US_ENGLISH, version_resource(name, version or "0", exe.name))]
    unstamped = None
    if icon and not icon.is_file():
        unstamped = f"{icon.name} is not there, so the executable carries no icon"
    elif icon:
        png = icon.read_bytes()
        size = png_size(png)
        if size and max(size) <= MAX_ICON_SIDE:
            blocks += [(RT_ICON, NEUTRAL, png), (RT_GROUP_ICON, NEUTRAL, group_icon(png, *size))]
        else:
            unstamped = f"{icon.name} is not a PNG of at most {MAX_ICON_SIDE}x{MAX_ICON_SIDE}, so the executable carries no icon"

    handle = kernel.BeginUpdateResourceW(str(exe), False)
    if not handle:
        return f"its resources could not be opened (error {ctypes.get_last_error()})"
    for kind, language, data in blocks:
        if not kernel.UpdateResourceW(handle, kind, 1, language, data, len(data)):
            error = ctypes.get_last_error()
            kernel.EndUpdateResourceW(handle, True)
            return f"its resources could not be written (error {error})"
    if not kernel.EndUpdateResourceW(handle, False):
        return f"its resources could not be saved (error {ctypes.get_last_error()})"
    return unstamped


# The package's folder for the engine's files. The package's engine.json points to it.
PACKAGE_ENGINE = "engine"

# The keys of a shipping engine's engine.json that are for building a game, which a package leaves out.
NOT_IN_A_PACKAGE = ("package", "tool", "templates", "examples", "shippingEngine")


def package_files(listed: Path) -> tuple[dict[str, str], dict[str, str]]:
    """Return what a package carries of a folder, a project's or the engine's, as that folder's last cook wrote it in `listed`.

    There are two tables, each from a file's place in the package to where it comes from. The folder's own files are relative to the folder, and the cooked files to the folder `listed` is in.
    """
    try:
        said = json.loads(listed.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        die(f"{listed} does not read ({e}); cook the project again")

    def files(key: str) -> dict[str, str]:
        part = said.get(key) if isinstance(said, dict) else None
        if not isinstance(part, dict) or not all(isinstance(k, str) and isinstance(v, str) for k, v in part.items()):
            die(f"{listed} lists no {key}; cook the project again")
        return part

    return files("files"), files("cook")


def copy_listed(label: str, root: Path, listed: Path, out: Path):
    """Copy into `out`, as the step `label`, the files that the cook of the folder at `root` listed in `listed` (package_files)."""
    files, cook = package_files(listed)
    # These files alone, because `out` may hold more of the package.
    with step(label, *(out / to for to in (*files, *cook))):
        for at, part in ((root, files), (listed.parent, cook)):
            for to, src in sorted(part.items()):
                (out / to).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(at / src, out / to)


def package_engine_json(engine: Engine, programs: Path, out: Path, cooked: Path, hosts: dict[str, str]) -> dict:
    """Return what the engine.json of the package in `out` says: the engine's own without the keys of NOT_IN_A_PACKAGE, with paths from `programs`."""
    def at(folder: Path) -> str:
        return Path(os.path.relpath(folder, programs)).as_posix()

    said = {key: value for key, value in engine.said.items() if key not in NOT_IN_A_PACKAGE}
    said.update(
        engine=at(out / PACKAGE_ENGINE),
        engineCooked=at(cooked),
        licenses=at(out / engine.licenses.name),
        project=at(out),
        tree=False,
        hosts=hosts
    )
    return said


def shipping_engine_for(development_engine: bool, jobs: int | None) -> Engine:
    """Return the engine a package is built on: the shipping engine, which the engine's tree builds first, unless the development engine is asked for."""
    dev = development()
    if development_engine:
        return dev
    if dev.tree:
        return build_shipping_engine(dev, jobs)
    if not dev.shipping_engine:
        die(
            f"this SDK carries no shipping engine ({dev.file} names none), so it packages no game for players.\n"
            f"     `vkm package --development` packages one on the development engine, for testing; an SDK from a release carries one."
        )
    return shipping(dev) or die(f"{dev.shipping_engine / ENGINE_FILE}, this SDK's shipping engine, is not there; reinstall the SDK")


@dataclass(frozen=True)
class Package:
    """What `vkm package` or `vkm bench` asked one package of a game to carry, and where it goes."""

    project: Project
    # The package's folder. None puts it among the project's packages, as <name>-<version>-<platform>.
    out: Path | None = None
    # Whether an archive of it is made beside it.
    archive: bool = False
    # With asserts on, for testing and not for players.
    development_engine: bool = False
    # How many jobs the builds of its engine and its module may run at once.
    jobs: int | None = None

    @property
    def folder(self) -> Path:
        """The folder the game goes into."""
        tag = "-".join(part for part in (self.project.file_name, self.project.file_version, platform_tag()) if part)
        return (self.out or self.project.folders.dist / tag).absolute()


def cmd_package(args) -> int:
    choices = Package(
        describe(args.project),
        archive=args.archive,
        development_engine=args.development,
        jobs=args.jobs
    )
    rc, folder, _ = package(choices)
    # The only thing on stdout, because the editor reads it there.
    if folder:
        print(folder, flush=True)
    return rc


# A tarball keeps the links between libraries and the executable bits.
ARCHIVE = ("zip", ".zip") if os.name == "nt" else ("gztar", ".tar.gz")


def symbols_of(game: Path) -> Path:
    """Return the folder for the debug info split out of the game in the folder `game`."""
    return game.parent / (game.name + "-symbols")


def archive_of(game: Path) -> Path:
    """Return the path of the archive of the game in the folder `game`."""
    return game.parent / (game.name + ARCHIVE[1])


def package(choices: Package) -> tuple[int, Path | None, Path | None]:
    """Put a project together as a standalone game. Return the exit code, and the game's folder and its executable when the game was made."""
    start = time.monotonic()
    project = choices.project
    if not project.file_name:
        die(f"'{project.name}' holds nothing that a file's name can, and the game's files are named after it; give the project another name in its settings")
    engine = shipping_engine_for(choices.development_engine, choices.jobs)
    if rc := cook(project) or build_module(project, engine, jobs=choices.jobs):
        return rc, None, None
    module = module_file(project, engine)
    if not module.is_file():
        die(f"the build left no module at {module}, and the runtime plays nothing without one")

    say(f"packaging {project.name}")
    game_exe = assemble_in_place(choices, engine, module)
    say_what_was_made(choices, engine, game_exe, time.monotonic() - start)
    return 0, choices.folder, game_exe


def assemble_in_place(choices: Package, engine: Engine, module: Path) -> Path:
    """Put the game together in a hidden folder beside its place and move it in once every step has passed, so a run that fails leaves the last package whole. Return the game's executable, in its final place."""
    out = choices.folder
    partial = out.parent / f".{out.name}.partial"
    try:
        # A run that was killed had no chance to clean up.
        for left in sorted(out.parent.glob(".*.partial")):
            say(f"deleting {left.name}, a package a stopped run left half made")
            shutil.rmtree(left)
        partial.mkdir(parents=True)
        made = assemble(choices, engine, module, partial / out.name)
        if choices.archive:
            with step("archiving"):
                # Root gives what it unpacks to the user that the archive names, who is a stranger on a player's machine or a server.
                shutil.make_archive(str(partial / out.name), ARCHIVE[0], root_dir=partial, base_dir=out.name, owner="root", group="root")
        # Delete the last package with its symbols and its archive, and move this one in.
        with step("putting it in its place"):
            for old in (out, symbols_of(out), archive_of(out)):
                if old.is_dir():
                    shutil.rmtree(old)
                elif old.exists():
                    old.unlink()
            for part in partial.iterdir():
                part.rename(out.parent / part.name)
    except OSError as e:
        die(f"could not package {choices.project.name}: {e}")
    finally:
        try:
            if partial.is_dir():
                shutil.rmtree(partial)
        except OSError as e:
            say(f"could not delete {partial} ({e}); the next package deletes it")
    return out / made.relative_to(partial / out.name)


def say_what_was_made(choices: Package, engine: Engine, game_exe: Path, seconds: float):
    """Say where the game, its symbols and its archive went, which engine it runs on, how long it took and how big it is."""
    out = choices.folder
    note("")
    if symbols_of(out).is_dir():
        note(f"  its symbols  {typed(symbols_of(out))}  (keep them to read a crash; do not ship them)")
    if choices.archive:
        note(f"  archived as  {typed(archive_of(out))}  ({megabytes(archive_of(out).stat().st_size)})")
    note(f"  play it      {typed(game_exe)}")
    if not engine.shipping:
        note("  engine       the development one, asserts on - for testing, not for players")
    note(f"  took         {seconds:.1f} s, {megabytes(size_of(out))}")


def assemble(choices: Package, engine: Engine, module: Path, out: Path) -> Path:
    """Write the game into the empty folder `out`, laid out as an install of its engine, and return its executable. Its symbols go beside it."""
    programs = out / engine.dir.name
    hosts = copy_programs(choices, engine, module, programs)
    copy_files(choices.project, engine, out)
    # The engine's folder in a package has the shape of a project's, so its cook is where a project keeps its own.
    cooked = out / PACKAGE_ENGINE / choices.project.folders.cooked.name
    said = package_engine_json(engine, programs, out, cooked, hosts)
    (programs / ENGINE_FILE).write_text(json.dumps(said, indent=2, sort_keys=True, ensure_ascii=False) + "\n", encoding="utf-8")

    game_exe = programs / hosts["runtime"]
    finish_programs(choices, game_exe, module_libraries(module, engine), symbols_of(out))
    return game_exe


# The entry of a game's module that says what a player is, without which a server refuses the game (src/engine/system/script/module/script_module.cpp).
NETWORK_ENTRY = "vkmSetupNetwork"


def takes_players(module: Path) -> bool:
    """Return whether the gameplay module at `module` has NETWORK_ENTRY. A library's file holds the name of each function that it exports, ended by a zero byte, on Linux as on Windows."""
    return NETWORK_ENTRY.encode() + b"\0" in module.read_bytes()


def copy_programs(choices: Package, engine: Engine, module: Path, programs: Path) -> dict[str, str]:
    """Copy the programs, their libraries and the gameplay module into the new folder `programs`. Return each program's file name by its role, as the package's engine.json lists them."""
    programs.mkdir(parents=True)
    name = choices.project.file_name
    hosts = {"runtime": name + EXE}
    with step("the runtime, as the game", programs / hosts["runtime"]):
        shutil.copy2(engine.host("runtime"), programs / hosts["runtime"])

    # The game's server hosts its multiplayer game, also when the game starts it from its menu (docs/net/using.md).
    if takes_players(module):
        hosts["server"] = name + "-server" + EXE
        with step("the server, as the game's", programs / hosts["server"]):
            shutil.copy2(engine.host("server"), programs / hosts["server"])

    # The names of a versioned library (libglfw.so -> libglfw.so.3) are links, which the loader follows, so they are copied as links.
    copied = 0
    with step("engine libraries"):
        for pattern in ("*.so*", "*.dll"):
            for lib in engine.dir.glob(pattern):
                shutil.copy2(lib, programs / lib.name, follow_symlinks=False)
                copied += 1
    if not copied:
        die(f"no engine libraries in {engine.dir}; a package without them would run only on this machine")

    with step("the gameplay module", programs / module.name):
        shutil.copy2(module, programs / module.name)
    return hosts


def copy_files(project: Project, engine: Engine, out: Path):
    """Copy into `out` the engine's files that a game reads, the licenses, and the project's files, as the two cooks list them."""
    # A shipping engine's folder holds only its programs.
    data = development().engine
    copy_listed("engine programs and files, as its cook lists them", data, project.engine_package_list, out / PACKAGE_ENGINE)

    # The engine's build gathers the license of everything built into the game.
    own = engine.licenses / f"{engine.name}.txt"
    if not own.is_file():
        die(f"no {own}; the licenses go with every copy of the engine")
    with step("the licenses", out / engine.licenses.name):
        shutil.copytree(engine.licenses, out / engine.licenses.name)

    copy_listed("project files, as its cook lists them", project.root, project.package_list, out)


def finish_programs(choices: Package, game_exe: Path, libraries: list[Path], symbols: Path):
    """Move the programs' debug info to `symbols`, stamp the executable for Explorer on Windows, add the game's own `libraries`, and check that the game loads no library the package does not carry."""
    with step("debug info, moved out beside the package", symbols):
        split = split_debug_info(game_exe.parent, symbols)
    if not split:
        say("no objcopy on PATH, so the package keeps its debug info")

    # After the split, because objcopy must read the executable as the linker wrote it.
    if os.name == "nt":
        with step("its icon and version, for Explorer"):
            unstamped = stamp_windows_exe(game_exe, choices.project.name, choices.project.version, choices.project.icon_file)
        if unstamped:
            say(f"{game_exe.name}: {unstamped}")

    # After the split too, because another maker's library goes out as they signed it.
    for library in libraries:
        with step(f"the game's own {library.name}", game_exe.with_name(library.name)):
            shutil.copy2(library, game_exe.with_name(library.name))

    with step("checking it carries every library it loads"):
        borrowed = borrowed_libraries(game_exe.parent)
    if borrowed:
        die(
            "the package borrows libraries it does not carry, so it would run only on this machine. "
            "It carries each shared library that CMakeLists.txt links as a target (docs/recipes/bring-a-library.md).\n  " + "\n  ".join(borrowed)
        )
