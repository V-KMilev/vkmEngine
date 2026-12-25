"""Compile a project's module and cook its assets."""

from __future__ import annotations

import re
import shutil
import subprocess
import time
from pathlib import Path

from . import shell
from .engine import ENGINE_FILE, Engine, development, shipping, shipping_tree
from .project import Project, describe
from .shell import capture, die, note, program, run, say
from .toolchain import build_tools, missing_c_headers, module_compiler, pinned_compiler, tools_on_path


def cmake_cache(build: Path) -> dict:
    """Return the CMakeCache.txt of the build tree at `build` as name -> value, empty when there is none."""
    try:
        lines = (build / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return {}
    entries = (re.match(r"([^#/][^:=]*):[A-Z_]+=(.*)$", line) for line in lines)
    return {m.group(1): m.group(2) for m in entries if m}


def configured_for_another(build: Path, source: Path, configure: list, compiler: str | None, remembered: dict[str, str]) -> str | None:
    """Say what the tree at `build` was configured with that this run would change, or return None.

    A build tree keeps the sources, the compiler and the paths of its first configure, so a copied project would build its original. `remembered` names the paths to check, each with the words to say it in.
    """
    cache = cmake_cache(build)

    def same(cached: str, wanted) -> bool:
        return Path(cached).resolve() == Path(wanted).resolve()

    home = cache.get("CMAKE_HOME_DIRECTORY")
    if home and not same(home, source):
        return f"the sources in {Path(home)}"
    for arg in map(str, configure):
        name, _, value = arg[2:].partition("=")
        cached = cache.get(name)
        if arg.startswith("-D") and name in remembered and cached and not same(cached, value):
            return f"{remembered[name]} {Path(cached)}"
    used = cache.get("CMAKE_CXX_COMPILER")
    wanted = compiler and (shutil.which(compiler) or compiler)
    if used and wanted and not same(used, wanted):
        return f"the compiler {Path(used)}"
    return None


def cmake_path(path) -> str:
    """Return `path` as CMake reads it, with forward slashes: CMake takes a backslash for an escape."""
    return Path(path).as_posix()


def cmake_build(
    label: str,
    source: Path,
    build: Path,
    configure: list,
    compiler: str | None = None,
    remembered: dict[str, str] | None = None,
    jobs: int | None = None
) -> int:
    """Configure a CMake build tree once, then build only what changed in it.

    CMake cannot change `compiler` later, so a tree that was configured for another one, or for other sources or `remembered` paths, is deleted and configured again.
    """
    cmake = program("cmake") or die("cmake is not on PATH. Install CMake 3.28 or newer.")

    other = configured_for_another(build, source, configure, compiler, remembered or {})
    if other:
        say(f"{build} was configured for {other}; starting it over")
        shutil.rmtree(build)

    # After a failed configure, every later one fails on the choices it cached.
    generated = ("build.ninja", "Makefile", "CMakeFiles/Makefile.cmake")
    configured = any((build / g).exists() for g in generated) or any(build.glob("*.sln"))
    if (build / "CMakeCache.txt").exists() and not configured:
        say(f"{build} holds a configure that never finished; starting it over")
        shutil.rmtree(build)

    if not configured:
        cfg = [cmake, "-S", source, "-B", build, *configure]
        if compiler:
            # CMake would fall back to another compiler.
            if not Path(compiler).exists() and not shutil.which(compiler):
                die(f"the engine was built with '{compiler}', which is not on this machine.\n     Install it, or rebuild the engine here.")
            cfg.append(f"-DCMAKE_CXX_COMPILER={cmake_path(compiler)}")
        if program("ninja"):
            cfg += ["-G", "Ninja"]

        # Show CMake's output only when it fails, or with -v.
        say(f"configuring {label}")
        rc, out = capture(cfg)
        if rc or shell.VERBOSE:
            note(out, end="")
        if rc:
            say(f"configuring {label} failed; the output above says why")
            return rc

    say(f"building {label}")
    step = [cmake, "--build", build]
    if jobs:
        step += ["--parallel", str(jobs)]
    return run(step)


def tree(project: Project, engine: Engine) -> Path:
    """Return vkm's build tree for `project`'s module, one for each kind of engine."""
    return project.folders.build / ("shipping" if engine.shipping else "development")


def module_file(project: Project, engine: Engine) -> Path:
    """Return where `project`'s module is written when it is built against `engine`. One for a shipping engine stays in its own build tree, so it never replaces the one the development hosts load."""
    return tree(project, engine) / engine.module if engine.shipping else project.module


def build_module(project: Project, engine: Engine, jobs: int | None = None) -> int:
    """Compile a project's sources into its module, in the project's build tree for `engine`."""
    if not (project.root / "CMakeLists.txt").is_file():
        say(f"{project.name} has no CMakeLists.txt, so there is no module to build")
        return 0
    if not engine.package.is_dir():
        die(f"no {engine.name} package in {engine.package}, where {engine.file} says; build the engine again, or reinstall the SDK")

    found_at = f"{engine.name}_DIR"
    configure = [f"-D{found_at}={cmake_path(engine.package)}"]
    if engine.shipping:
        configure.append(f"-DVKM_MODULE_DIR={cmake_path(module_file(project, engine).parent)}")
    # Without a configuration, CMake would not optimize.
    if engine.build_type:
        configure.append(f"-DCMAKE_BUILD_TYPE={engine.build_type}")

    tools_on_path(build_tools(engine))
    rc = cmake_build(
        f"{project.name}{' for shipping' if engine.shipping else ''}",
        project.root,
        tree(project, engine),
        configure,
        compiler=module_compiler(engine),
        remembered={found_at: "the engine in", "VKM_MODULE_DIR": "the module folder"},
        jobs=jobs
    )
    # The compiler names a header or an object file that it did not find, and not what brings it.
    if rc and (missing := missing_c_headers(engine)):
        say("\n     ".join(missing))
    return rc


def build_shipping_engine(dev: Engine, jobs: int | None) -> Engine:
    """Build the shipping engine (VKM_SHIPPING) from the source tree that `dev` was built from, or bring it up to date, with the compiler of `dev`."""
    if not shipping(dev):
        say("the shipping engine is built once, which takes a while; later packages build only what changed")
    # A pinned engine's compiler is given as the name of a tool in toolchain.json (VKM_COMPILER), and any other by its path.
    pinned = pinned_compiler(dev)
    tools_on_path(build_tools(dev))
    rc = cmake_build(
        "the shipping engine",
        dev.engine,
        shipping_tree(dev),
        ["-DVKM_SHIPPING=ON", *([f"-DVKM_COMPILER={pinned[0].name}"] if pinned else [])],
        compiler=None if pinned else dev.compiler,
        remembered={"VKM_COMPILER": "the pinned"},
        jobs=jobs
    )
    if rc:
        die("the shipping engine did not build; the output above says why")
    return shipping(dev) or die(f"the shipping engine built, but wrote no {ENGINE_FILE} where vkm reads it, in {shipping_tree(dev)}")


# As vkmLog spells its levels (LEVEL_NAMES, modules/vkmLog/vkm_log/logger.h), which tests/cli checks. `vkm cook` shows every line of the LOUD ones.
LEVELS = ("DEBUG", "INFO", "WARNING", "ERROR", "FATAL")
LOUD = LEVELS[LEVELS.index("WARNING"):]

# The category of the cook's own steps, VKM_LOG_CATEGORY in app/cook/main.cpp, which tests/cli checks.
COOK_CATEGORY = "COOK"

# As vkmLog writes a line: "[time] [TAG] [CATEGORY] [LEVEL] message". The category may be missing.
LOG_LINE = re.compile(r"^\[[^\]]*\] \[[^\]]*\] (?:\[([^\]]+)\] )??\[(" + "|".join(LEVELS) + r")\] (.*)$")


def cook_says(line: str) -> str | None:
    """Return what `vkm cook` shows of a line the cook printed, or None. It shows the cook's own steps, and every warning and error."""
    m = LOG_LINE.match(line.rstrip("\n"))
    if not m or (m.group(1) != COOK_CATEGORY and m.group(2) not in LOUD):
        return None
    level = f"{m.group(2).lower()}: " if m.group(2) in LOUD else ""
    return f"  {level}{m.group(3)}"


def cook(project: Project) -> int:
    """Cook a project and show the cook's own steps and its warnings, and the rest of its log when it fails."""
    exe = development().host("cook")
    if shell.VERBOSE:
        return run([exe, project.root])

    say(f"cooking {project.name}")
    start = time.monotonic()
    held = []
    proc = subprocess.Popen(
        [str(exe), str(project.root)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        encoding="utf-8",
        errors="replace"
    )
    for line in proc.stdout:
        held.append(line)
        shown = cook_says(line)
        if shown is not None:
            note(shown)
    rc = proc.wait()
    if rc:
        note("".join(held), end="")
        say(f"cooking {project.name} failed (code {rc}); its whole log is above")
        return rc
    say(f"cooked in {time.monotonic() - start:.1f} s")
    return 0


def up_to_date(project: Project, jobs: int | None) -> int:
    """Build and cook a project, so what starts next is what is on disk."""
    return build_module(project, development(), jobs=jobs) or cook(project)


def cmd_build(args) -> int:
    return build_module(describe(args.project), development(), jobs=args.jobs)


def cmd_cook(args) -> int:
    return cook(describe(args.project))
