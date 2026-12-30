"""A project as the engine reads it: vkm finds one, makes one, moves one to this engine, and deletes what the tools wrote into it."""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
from pathlib import Path

from . import shell
from .engine import TOOL_DIR, development
from .shell import die, listen_for_stop, megabytes, note, say, show, size_of, typed


# The cook's flags that ask the engine about a project, or make a project this engine's (app/cook/questions.cpp).
DESCRIBE = "--describe"
UPDATE = "--update"
NAME = "--name"

# What a person is told when no project is found.
NO_PROJECT = "Name a project's folder, or make one with `vkm new <name>`."

# The names of what the tools write into a project, in .gitignore's syntax, which becomes a new project's .gitignore. tests/cli checks that describe's `generated` folders agree.
GENERATED_FILE = TOOL_DIR / "generated.txt"

# The manual on the web, whose first page has no address of its own. Every other page is at its path under docs/.
MANUAL = "https://vkmengine.com/docs/"
FIRST_PAGE = "getting-started"

# In the engine's folder, a tree's and an SDK's (cmake/install.cmake). Each release lists there, under Breaking, what a project made for an older one must change.
CHANGELOG = "CHANGELOG.md"

# As vkmLog spells its levels (LEVEL_NAMES, modules/vkmLog/vkm_log/logger.h), which tests/cli checks. vkm shows every line of the LOUD ones.
LEVELS = ("DEBUG", "INFO", "WARNING", "ERROR", "FATAL")
LOUD = LEVELS[LEVELS.index("WARNING"):]

# The category of the cook's own steps, VKM_LOG_CATEGORY in app/cook/main.cpp, which tests/cli checks.
COOK_CATEGORY = "COOK"

# As vkmLog writes a line: "[time] [TAG] [CATEGORY] [LEVEL] message". The category may be missing.
LOG_LINE = re.compile(r"^\[[^\]]*\] \[[^\]]*\] (?:\[([^\]]+)\] )??\[(" + "|".join(LEVELS) + r")\] (.*)$")


class Folders:
    """A project's folders by their role, as the cook gave them (roots.h's VKM_PROJECT_FOLDERS), such as `project.folders.sources`."""

    def __init__(self, said: dict, source: str):
        self._said = said
        self._source = source

    def __getattr__(self, name: str) -> Path:
        if name.startswith("_"):
            raise AttributeError(name)
        if name not in self._said:
            die(f"{self._source} names no folder '{name}'; vkm and the engine disagree, so reinstall the SDK or build the engine again")
        return Path(self._said[name])


class Project:
    """A project as the engine reads it, which is what the cook prints for DESCRIBE. Every path is absolute."""

    def __init__(self, said: dict, source: str):
        def needed(key: str):
            if key not in said:
                die(f"{source} said nothing of '{key}'; vkm and the engine disagree, so reinstall the SDK or build the engine again")
            return said[key]

        def path_or_none(text: str) -> Path | None:
            return Path(text) if text else None

        self.root = Path(needed("root"))
        self.name: str = needed("name")
        self.version: str = needed("version")
        # The same two without what a file's name cannot hold. A name such as "???" leaves nothing.
        self.file_name: str = needed("fileName")
        self.file_version: str = needed("fileVersion")
        self.icon_file = path_or_none(needed("iconFile"))
        self.made_for: str = needed("madeFor")
        # Whether this engine builds and runs the project as it is (compatibleEngine).
        self.fits = bool(needed("fits"))
        self.entry: str = needed("entry")
        self.entry_file = path_or_none(needed("entryFile"))
        self.folders = Folders(needed("folders"), source)
        # The folders the tools make, as names in the project's root, in the order of GENERATED_FILE.
        self.generated: tuple[str, ...] = tuple(needed("generated"))
        self.module = Path(needed("module"))
        self.table = Path(needed("table"))
        # The files a package carries: the project's, as its last cook listed them, and the engine's own, as the engine's build did.
        self.package_list = Path(needed("packageList"))
        self.engine_package_list = Path(needed("enginePackageList"))

    def part(self, path: Path) -> str:
        """Return `path` as a person reads it: from the project's root, with `/` between its parts."""
        return path.relative_to(self.root).as_posix()


def ask_cook(where: Path, *flags: str) -> tuple[int, str, list[str]]:
    """Run the development engine's cook on `where` with `flags`. Return its exit code, its standard output, which is its answer, and the lines of its log."""
    cmd = [development().host("cook"), where, *flags]
    if shell.VERBOSE:
        show(cmd)
    done = subprocess.run(
        [str(c) for c in cmd],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        encoding="utf-8",
        errors="replace"
    )
    return done.returncode, done.stdout, done.stderr.splitlines()


def cook_says(line: str, steps: bool = False) -> str | None:
    """Return what vkm shows of a line of the cook's log, or None. It shows every warning and error, and with `steps` the cook's own steps."""
    m = LOG_LINE.match(line.rstrip("\n"))
    if not m:
        return None
    category, level, message = m.groups()
    if level in LOUD:
        return f"  {level.lower()}: {message}"
    return f"  {message}" if steps and category == COOK_CATEGORY else None


def look(where: str | Path | None) -> Project | str:
    """Return the project at `where`, or in the nearest folder above it, or the words for why there is none. Stop at one that the engine cannot use. None starts from the current folder."""
    start = Path(where or ".").resolve()
    rc, out, err = ask_cook(start, DESCRIBE)
    try:
        answer = json.loads(out)
    except ValueError:
        answer = None
    if err and (rc or shell.VERBOSE):
        note("\n".join(err))

    source = f"{development().host('cook').name} {DESCRIBE}"
    if rc == 1 and isinstance(answer, dict):
        if isinstance(answer.get("none"), str):
            return answer["none"]
        if isinstance(answer.get("error"), str):
            die(answer["error"])
    if rc or not isinstance(answer, dict):
        note(out, end="")
        die(f"{source} gave no answer vkm reads (code {rc}); what it printed is above")
    return Project(answer, source)


def describe(where: str | Path | None) -> Project:
    """Return the project at `where` or above it, as `look` finds it. Stop and say why when there is none."""
    found = look(where)
    if isinstance(found, str):
        die(f"{found}\n     {NO_PROJECT}")
    return found


def make_this_engines(root: Path, *naming: str) -> int:
    """Make the project at `root` this engine's, and return the cook's exit code. The cook warns of each setting that it cannot read, and those lines are shown. `naming` may be NAME and a new name for the project."""
    rc, out, err = ask_cook(root, UPDATE, *naming)
    words = out.splitlines() + err
    if not (rc or shell.VERBOSE):
        words = [said for said in map(cook_says, words) if said]
    if words:
        note("\n".join(words))
    return rc


def template_folder(chosen: str) -> Path:
    """Return the folder of the template `chosen`: a folder's path, or a name among the engine's templates and then among its examples."""
    if "/" in chosen or os.sep in chosen or chosen in (os.curdir, os.pardir):
        return Path(chosen).resolve()
    engine = development()
    places = (engine.templates, engine.examples)
    for place in places:
        if (place / chosen).is_dir():
            return place / chosen
    known = sorted({d.name for place in places if place.is_dir() for d in place.iterdir() if d.is_dir()})
    die(f"no template or example called '{chosen}' in {places[0]} or {places[1]} (there are: {', '.join(known) or 'none'})")


def on_the_web(readme: str) -> str:
    """Return an example's `readme` with each link into the engine's docs/ as that page's address on the web."""
    def address(link) -> str:
        return f"]({MANUAL}" + ("" if link[1] == FIRST_PAGE else f"{link[1]}/")

    return re.sub(r"\]\(\.\./\.\./docs/([\w/-]+)\.md", address, readme)


def copy_project(template: Path, made_from: Project, dest: Path):
    """Copy the folder `template`, which holds the project `made_from`, into `dest`, and make the copy this engine's, named for its folder."""
    # The tools write into the project's root alone. A folder of the same name deeper down is the template's own. No repository goes along, the project's or a submodule's, because a push from the copy would go to the first project's.
    shutil.copytree(
        template,
        dest,
        dirs_exist_ok=True,
        ignore=lambda folder, _names: (".git", *(made_from.generated if Path(folder) == template else ()))
    )
    if not (dest / ".gitignore").exists():
        shutil.copyfile(GENERATED_FILE, dest / ".gitignore")
    # An example's README links the docs/ in the engine's folder, which a copy is not in.
    readme = dest / "README.md"
    if template.parent == development().examples and readme.is_file():
        readme.write_bytes(on_the_web(readme.read_bytes().decode("utf-8")).encode("utf-8"))
    if rc := make_this_engines(dest, NAME, dest.name):
        die(f"could not make {dest} a project of this engine (code {rc}); what the engine said is above")


def delete_copy(dest: Path, existed: bool):
    """Delete what copy_project made before it failed: the folder `dest`, or only what is in it when the folder was there before."""
    try:
        for made in (dest.iterdir() if existed else (dest,)):
            if made.is_dir():
                shutil.rmtree(made)
            elif made.exists():
                made.unlink()
    except OSError as e:
        say(f"could not delete all of {dest} ({e}); delete it before you try again")


def cmd_new(args) -> int:
    template = template_folder(args.template)
    # Read before anything is copied, so a template that is not a project leaves nothing behind.
    made_from = describe(template)
    if made_from.root.resolve() != template.resolve():
        die(f"'{template}' is no project, but a folder in {made_from.root}")

    dest = Path(args.name).resolve()
    # The copy would copy itself again and again.
    if template.resolve() in dest.parents:
        die(f"'{dest}' is inside '{template}', the project to copy")
    try:
        existed = dest.exists()
        if existed and any(dest.iterdir()):
            die(f"'{dest}' already exists and is not empty")
        listen_for_stop()
        try:
            copy_project(template, made_from, dest)
        except BaseException:  # A Ctrl+C or a stop leaves nothing half made either.
            delete_copy(dest, existed)
            raise
    except OSError as e:
        die(f"could not make {dest}: {e}")

    print(f"created {dest}")
    print(f"  cd {typed(args.name)}")
    print("  vkm edit")
    print("  vkm run")
    return 0


def delete_part(project: Project, target: Path) -> bool:
    """Delete the folder `target` of `project` and say so. Return whether there was one."""
    if not target.exists():
        return False
    size = size_of(target)
    try:
        shutil.rmtree(target)
    except OSError as e:
        die(f"could not delete {target}: {e}\n     Close what runs from the project, and try again.")
    print(f"  deleted {project.part(target)}/ ({megabytes(size)})")
    return True


def cmd_update(args) -> int:
    """Make a project name this engine as the one it is made for, delete the module built for the old one, and say where the changes that the project needs are listed."""
    project = describe(args.project)
    engine = development()
    if project.made_for == engine.version:
        say(f"{project.name} is made for this engine, {engine.version}, already")
        return 0

    if rc := make_this_engines(project.root):
        die(f"could not move {project.name} to this engine (code {rc}); what the engine said is above")
    say(f"{project.name} is made for {engine.version} now, not {project.made_for or 'an engine it never named'}")
    # A host refuses a module built against another engine.
    delete_part(project, project.folders.bin)
    note(f"What its code and its files must change, release by release, is under Breaking in {engine.engine / CHANGELOG}")
    return 0


def cmd_clean(args) -> int:
    project = describe(args.project)
    packages = project.folders.dist
    removed = 0
    # A package is kept to hand out, so it goes only when asked.
    for name in project.generated:
        target = project.root / name
        if target == packages and not args.all:
            continue
        if delete_part(project, target):
            removed += 1
    if not removed:
        say("nothing to clean")
    elif not args.all and packages.exists():
        say(f"{project.part(packages)}/ is kept; `vkm clean --all` deletes the packages too")
    return 0
