"""Check the engine, the toolchain and the project."""

from __future__ import annotations

import os
import platform
import shutil
import sys
from pathlib import Path

from .engine import development, shipping, shipping_tree
from .project import NO_PROJECT, look
from .shell import program
from .toolchain import build_tools


def cmd_doctor(args) -> int:
    """Check the engine, the toolchain and the project, and print a fix for each problem."""
    problems = 0

    def report(state: str, what: str, found: str, fix: str = ""):
        nonlocal problems
        if state == "!!":
            problems += 1
        print(f"  [{state}] {what:<13} {found}")
        if fix:
            print(f"       {'':<13} -> {fix}")

    dev = development()
    version = dev.version
    print("engine")
    layout = "the engine's build tree" if dev.tree else "an installed SDK"
    report("ok", "version", f"{dev.name} {version}, {layout} at {dev.engine}")
    missing = [f"{role} ({file})" for role, file in dev.hosts.items() if not (dev.dir / file).is_file()]
    if missing:
        report("!!", "hosts", "missing " + ", ".join(missing), "build the engine, or reinstall the SDK")
    else:
        report("ok", "hosts", ", ".join(dev.hosts))
    if dev.profiler:
        report("ok", "profiler", "Tracy built in, listening on this machine only")
    report("ok", "asserts", "on" if dev.asserts else "off in this build (VKM_ASSERTS)")
    ship = shipping(dev)
    if ship:
        report("ok", "shipping", f"built, at {ship.dir}; packages ship on it")
    elif dev.tree:
        report("--", "shipping", f"not built yet in {shipping_tree(dev)}", "`vkm package` builds it the first time")
    else:
        report("--", "shipping", "this SDK carries none, so `vkm package` packages only --development")

    print("toolchain")
    for tool in build_tools(dev):
        library = f", with the pinned {tool.libstdcxx}'s C++ library" if tool.libstdcxx else ""
        if tool.present():
            report("ok", tool.name, f"{tool.version}{library} at {tool.dir}")
        else:
            report("--", tool.name, f"{tool.version}, not fetched yet", "`vkm build` fetches it")
    if dev.pinned:
        # The pinned GCC compiles against the system's C library, as every native compiler does.
        if os.name != "nt" and not Path("/usr/include/stdio.h").is_file():
            report(
                "!!", "C headers", "the system's C library headers are missing",
                "install them: `sudo apt install libc6-dev` (Debian, Ubuntu), `glibc-devel` (Fedora)"
            )
    else:
        compiler = dev.compiler
        if Path(compiler).exists() or shutil.which(compiler):
            report("ok", "compiler", f"{compiler}, the one the engine was built with")
        else:
            report("!!", "compiler", f"the engine was built with {compiler}, which is not here", "install it, or rebuild the engine here")
        objcopy = program("objcopy")
        report("ok" if objcopy else "--", "objcopy", objcopy or "not on PATH; a package keeps its debug info")
    report("ok", "python", f"{platform.python_version()} at {sys.executable}")

    project = look(args.project)
    if isinstance(project, str):
        print("project")
        report("--", "project", project, NO_PROJECT)
        return 1 if problems else 0

    print(f"project {project.name}")
    report("ok", "directory", str(project.root))

    made_for = project.made_for
    if not made_for or made_for == version:
        report("ok", "made for", made_for or "no engine named")
    elif project.fits:
        report("ok", "made for", f"engine {made_for}, which this {version} builds as it is")
    else:
        report("!!", "made for", f"engine {made_for}, which this {version} does not build", "`vkm update` moves it to this one")

    module = project.part(project.module)
    sources = project.folders.sources
    files = [f for f in sources.rglob("*") if f.is_file()] if sources.is_dir() else []
    builds_first = "`vkm build`; run, serve and package build it first"
    if not project.module.is_file():
        report("--", "module", f"{module} not built yet", builds_first)
    elif any(f.stat().st_mtime > project.module.stat().st_mtime for f in files):
        report("--", "module", f"{module} is older than {project.part(sources)}/", builds_first)
    else:
        report("ok", "module", f"{module}, newer than {project.part(sources)}/")

    # A game without an entry scene does not start.
    if not project.entry:
        report("!!", "entry scene", "none: the game has no world to open", "name one in the project's settings, or Save As in the editor")
    elif project.entry_file and project.entry_file.is_file():
        report("ok", "entry scene", project.entry)
    else:
        report("!!", "entry scene", f"{project.entry} does not exist", "name another in the project's settings, or save that scene")

    if project.table.is_file():
        report("ok", "cook", f"{project.part(project.table)}, its table, is there")
    else:
        report("--", "cook", "not cooked yet", "`vkm cook`; run, serve and package cook first")

    print()
    print(f"{problems} problem(s)" if problems else "nothing wrong")
    return 1 if problems else 0
