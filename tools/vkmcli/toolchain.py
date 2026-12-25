"""The tools an SDK builds with, pinned in toolchain.json and fetched once for each user."""

from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile
from pathlib import Path

from .engine import Engine, TOOL_DIR, development
from .shell import EXE, die, megabytes, note, platform_tag, say


# Pinned for each platform. CI builds the SDK with the same file, so a module and the engine are built by the same compiler.
TOOLCHAIN_FILE = TOOL_DIR / "toolchain.json"

# Makes a Windows program read paths as UTF-8. The engine's own programs carry the same file.
UTF8_MANIFEST = TOOL_DIR / "utf8.manifest"

# The tries of a download, the first wait between two of them, and the longest silence, both in seconds. Each wait is twice the one before. A refusal (4xx) or a wrong file is not tried again.
DOWNLOAD_ATTEMPTS = 4
DOWNLOAD_WAIT = 5
DOWNLOAD_TIMEOUT = 60


def tools_cache() -> Path:
    """Return the folder pinned tools are unpacked into, one for each user. VKM_TOOLS_DIR overrides it."""
    if env := os.environ.get("VKM_TOOLS_DIR"):
        return Path(env)
    if os.name == "nt":
        return Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData" / "Local") / "vkm" / "tools"
    return Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "vkm" / "tools"


class Tool:
    """One pinned tool: an archive at a URL, with a known SHA-256, unpacked under tools_cache()."""

    def __init__(self, name: str, pin: dict):
        self.name = name
        self.version = pin["version"]
        self.url = pin["url"]
        self.sha256 = pin["sha256"]
        self.dir = tools_cache() / f"{name}-{self.version}"
        self.bin = self.dir / pin["bin"]
        self.marker = self.dir / ".vkm-sha256"
        # The pinned tool whose C++ library a Clang compiles against. On Linux that is GCC.
        self.libstdcxx = pin.get("libstdcxx")

    def present(self) -> bool:
        return self.marker.is_file() and self.marker.read_text(encoding="utf-8").strip() == self.sha256

    def ready(self):
        """Fetch the tool if it is missing, make its programs read paths as UTF-8 on Windows, and make a Clang use the C++ library it is pinned to, with a config file beside clang that it reads by itself."""
        if not self.present():
            self.fetch()
        if os.name == "nt":
            self.place_manifests()
        if not self.libstdcxx:
            return
        library = pinned_tools((self.libstdcxx,))[0]
        library.ready()
        installs = sorted((library.dir / "lib" / "gcc").glob(f"*/{library.version}"))
        if not installs:
            die(f"{library.name} {library.version} has no lib/gcc/*/{library.version} for {self.name} to use")
        config = f"--gcc-install-dir={installs[0].as_posix()}\n"
        for driver in ("clang", "clang++"):
            (self.bin / f"{driver}.cfg").write_text(config, encoding="utf-8")

    def place_manifests(self):
        """Put UTF8_MANIFEST beside each program, where Windows finds it for one that carries no manifest. GCC's linker and objcopy carry none, and would open no path that the system's code page cannot spell."""
        for programs in ("bin/*.exe", "*/bin/*.exe", "libexec/gcc/*/*/*.exe"):
            for program in self.dir.glob(programs):
                manifest = program.with_name(program.name + ".manifest")
                if not manifest.is_file():
                    shutil.copyfile(UTF8_MANIFEST, manifest)
                    program.touch()  # Windows remembers, by a program's path and time, that it had none.

    def fetch(self):
        """Download the tool, check its hash and unpack it. The unpacked tool is kept only when the hash matched."""
        import hashlib
        import http.client
        import tarfile
        import time
        import urllib.error
        import urllib.request
        import zipfile

        cache = tools_cache()
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            archive = Path(tmp) / self.url.rsplit("/", 1)[-1]
            say(f"fetching {self.name} {self.version}, once for every project")
            for attempt in range(DOWNLOAD_ATTEMPTS):
                digest = hashlib.sha256()
                try:
                    response = urllib.request.urlopen(self.url, timeout=DOWNLOAD_TIMEOUT)
                    with response as src, open(archive, "wb") as dst:
                        total = int(src.headers.get("Content-Length") or 0)
                        done = 0
                        shown = -1
                        while chunk := src.read(1 << 20):
                            dst.write(chunk)
                            digest.update(chunk)
                            done += len(chunk)
                            if total and sys.stderr.isatty() and done * 10 // total != shown:
                                shown = done * 10 // total
                                note(f"\r  {megabytes(done)} of {megabytes(total)}", end="")
                        if total and done != total:
                            raise http.client.IncompleteRead(b"", total - done)
                    if total and sys.stderr.isatty():
                        note("")
                    break
                except (OSError, http.client.HTTPException) as e:
                    refused = isinstance(e, urllib.error.HTTPError) and e.code < 500
                    if refused or attempt + 1 == DOWNLOAD_ATTEMPTS:
                        die(f"could not download {self.url}: {e}")
                    wait = DOWNLOAD_WAIT * 2 ** attempt
                    say(f"{self.name} did not download ({e}); trying again in {wait} s")
                    time.sleep(wait)
            if digest.hexdigest() != self.sha256:
                got = digest.hexdigest()
                die(f"{archive.name} is not the file {TOOLCHAIN_FILE.name} pins; its SHA-256 is {got}")

            unpacked = Path(tmp) / "unpacked"
            if archive.name.endswith(".zip"):
                with zipfile.ZipFile(archive) as z:
                    z.extractall(unpacked)
            else:
                with tarfile.open(archive) as t:
                    # The tar filter refuses paths that leave the folder, and a newer Python has it. With the stricter data filter, Ubuntu's Python 3.10 misreads the relative links of the pinned Python.
                    if hasattr(tarfile, "tar_filter"):
                        t.extractall(unpacked, filter="tar")
                    else:
                        t.extractall(unpacked)

            # When the archive holds one folder, that folder is the tool's.
            entries = list(unpacked.iterdir())
            root = entries[0] if len(entries) == 1 and entries[0].is_dir() else unpacked
            # A zip does not keep the executable bits.
            if os.name != "nt":
                for f in (root / self.bin.relative_to(self.dir)).iterdir():
                    if f.is_file():
                        f.chmod(f.stat().st_mode | 0o111)
            if self.dir.exists():
                shutil.rmtree(self.dir)
            shutil.move(str(root), str(self.dir))
            self.marker.write_text(self.sha256 + "\n", encoding="utf-8")


def pinned_tools(names) -> list[Tool]:
    """Return this platform's pinned tools called `names`, in that order."""
    pinned = json.loads(TOOLCHAIN_FILE.read_text(encoding="utf-8")) if TOOLCHAIN_FILE.is_file() else {}
    pins = pinned.get(platform_tag(), {})
    unknown = [n for n in names if n not in pins]
    if unknown:
        die(f"{TOOLCHAIN_FILE} pins no {', '.join(unknown)} for {platform_tag()}")
    return [Tool(name, pins[name]) for name in names]


def tools_on_path(tools: list[Tool]):
    """Make each of `tools` ready, and put their bin/ folders first on PATH, in order."""
    for tool in tools:
        tool.ready()
    dirs = [str(t.bin) for t in tools]
    rest = [p for p in os.environ.get("PATH", "").split(os.pathsep) if p and p not in dirs]
    os.environ["PATH"] = os.pathsep.join(dirs + rest)


# For each compiler that a pinned engine can record, the pinned tool it is in and the name of its C++ driver.
PINNED_COMPILERS = {"GNU": ("gcc", "g++"), "Clang": ("clang", "clang++")}


def pinned_compiler(engine: Engine) -> tuple[Tool, str] | None:
    """Return the pinned compiler that `engine` was built with and its C++ driver, or None when the engine's compiler is not pinned."""
    if not engine.pinned:
        return None
    name, driver = PINNED_COMPILERS.get(engine.compiler_id, (None, None))
    if not name:
        die(f"the engine records a pinned compiler vkm does not know: {engine.compiler_id}")
    return pinned_tools((name,))[0], driver


def build_tools(engine: Engine) -> list[Tool]:
    """Return what a module is built with against `engine`: the pinned CMake and Ninja, and the engine's compiler when it is pinned."""
    compiler = pinned_compiler(engine)
    return pinned_tools(("cmake", "ninja")) + ([compiler[0]] if compiler else [])


def module_compiler(engine: Engine) -> str:
    """Return the C++ compiler that builds a project's module against `engine`: the pinned one, or the one that its engine.json records."""
    compiler = pinned_compiler(engine)
    if compiler:
        return str(compiler[0].bin / (compiler[1] + EXE))
    return engine.compiler


# There on every Linux that has the headers of its C library.
C_HEADER = Path("/usr/include/stdio.h")


def missing_c_headers(engine: Engine) -> tuple[str, str] | None:
    """Say that the system lacks the headers of its C library, which a pinned compiler needs on Linux, and how to get them, or return None."""
    if not engine.pinned or os.name == "nt" or C_HEADER.is_file():
        return None
    return (
        "the system's C library headers are missing",
        "install them: `sudo apt install libc6-dev` (Debian, Ubuntu), `glibc-devel` (Fedora)"
    )


def toolchain_first():
    """Put the development engine's compiler first on PATH on Windows. The DLLs of MSYS2's environments share their names, so a compiler started from another environment's shell fails without a message."""
    if os.name != "nt":
        return
    compiler = module_compiler(development())
    found = Path(compiler) if Path(compiler).exists() else Path(shutil.which(compiler) or compiler)
    bindir = found.parent.resolve()
    rest = [p for p in os.environ.get("PATH", "").split(os.pathsep) if p and Path(p).resolve() != bindir]
    os.environ["PATH"] = os.pathsep.join([str(bindir)] + rest)


def cmd_toolchain(args) -> int:
    """Fetch the tools a build needs, or the ones named, and say where each one is."""
    tools = pinned_tools(tuple(args.tools)) if args.tools else build_tools(development())
    for tool in tools:
        tool.ready()
    for tool in tools:
        if args.path:
            print(tool.bin)
        elif args.dir:
            print(tool.dir)
        else:
            print(f"  {tool.name:<6} {tool.version:<8} {tool.dir}")
    return 0
