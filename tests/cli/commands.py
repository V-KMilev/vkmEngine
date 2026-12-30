"""vkm's commands that need no compiler."""

import contextlib
import io
import json
import os
import re
import shutil
import signal
import sys
import time
import types
import unittest
from pathlib import Path
from unittest import mock

import _vkm
from _vkm import vkm

from vkmcli import build, doctor, engine, package, project, shell  # noqa: E402 - _vkm put tools/ on the path


def described(folder) -> project.Project:
    """Return the project at `folder` as the engine reads it."""
    with contextlib.redirect_stdout(io.StringIO()):
        return project.describe(folder)


def layout() -> project.Project:
    """Return the default template as the engine reads it, for the names the engine gives a project's folders and files."""
    return described(engine.development().templates / "default")


def rewrite(folder: Path, **changed):
    """Change keys of the project.json in `folder` directly, as a person would. None deletes the key."""
    file = folder / "project.json"
    data = {**json.loads(file.read_text(encoding="utf-8")), **changed}
    file.write_text(json.dumps({k: v for k, v in data.items() if v is not None}, ensure_ascii=False), encoding="utf-8")


class Commands(unittest.TestCase):

    def test_a_path_that_leads_to_no_project_is_refused_saying_so(self):
        where = _vkm.scratch("no_project")
        game = where / "game"
        self.assertEqual(vkm("new", game).returncode, 0)
        empty = where / "empty"
        empty.mkdir()
        unread = where / "unread" / "project.json"
        unread.parent.mkdir()
        unread.write_text("{,", encoding="utf-8")
        # Each runs in a project, which must not be taken for the one that was asked for. What follows `--` is a path, also when it looks like an option.
        rows = [
            *((project.NO_PROJECT, command, empty) for command in ("cook", "build", "clean", "doctor")),
            *((f"vkm: {unread} does not read; mend it by hand", command, unread.parent) for command in ("cook", "doctor")),
            (f"'{game / 'gone'}' does not exist", "cook", "gone"),
            (f"'{game / '-DNAME=ON'}' does not exist", "build", "--", "-DNAME=ON"),
            (f"'{game / 'scenes/gone.json'}' does not exist", "doctor", "scenes/gone.json"),
            (f"'{game / 'gone'}' does not exist", "new", "copy", "-t", "./gone"),
        ]
        for said, *command in rows:
            with self.subTest(command):
                ran = vkm(*command, cwd=game)
                self.assertIn(said, ran.stdout)
                self.assertNotIn("Traceback", ran.stdout)
                # A project that does not read is the one thing to mend, for doctor too, which checks the engine anyway.
                if unread.parent in command:
                    self.assertNotIn(project.NO_PROJECT, ran.stdout)
                if unread.parent in command or command[0] != "doctor":
                    self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertFalse((game / "copy").exists())

    def test_new_makes_a_project_from_a_template_or_another_project_or_says_why_it_cannot(self):
        where = _vkm.scratch("new")
        dev = engine.development()
        game = where / "mygame"
        ran = vkm("new", game, answer=True)
        self.assertEqual((ran.returncode, ran.stderr), (0, ""))
        made = described(game)
        self.assertEqual((made.name, made.made_for), ("mygame", dev.version))
        for part in ("CMakeLists.txt", "src/module.cpp", "scenes/main.json"):
            self.assertTrue((game / part).is_file(), part)
        # The engine's first save would delete a key at its default, and the user would see a change to lines nobody touched.
        data = json.loads((game / "project.json").read_text(encoding="utf-8"))
        self.assertEqual(sorted(data), ["engineVersion", "entryScene", "name", "version"])
        self.assertIn("*.png filter=lfs", (game / ".gitattributes").read_text(encoding="utf-8"))
        generated = (_vkm.TOOLS / "generated.txt").read_text(encoding="utf-8")
        self.assertEqual((game / ".gitignore").read_text(encoding="utf-8"), generated)

        by_path = vkm("new", where / "by_path", "-t", dev.templates / "default")
        self.assertEqual(by_path.returncode, 0, by_path.stdout)
        self.assertEqual(described(where / "by_path").name, "by_path")

        # A copy leaves the history behind, where a submodule's .git is a file, and what the tools made.
        left = [game / ".git" / "config", game / "library" / ".git", *(game / name / "left.txt" for name in made.generated)]
        kept = [game / ".gitignore", *(made.folders.assets / name / "kept.txt" for name in made.generated)]
        for file in left + kept:
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text("mine", encoding="utf-8")
        copy = where / "from_here"
        here = vkm("new", copy, "-t", ".", cwd=game)
        self.assertEqual(here.returncode, 0, here.stdout)
        self.assertEqual(list(copy.rglob(".git")), [])
        for file in left:
            self.assertFalse((copy / file.relative_to(game)).exists(), file)
        for file in kept:
            self.assertEqual((copy / file.relative_to(game)).read_text(encoding="utf-8"), "mine", file)

        (where / "file").write_text("mine", encoding="utf-8")
        for name, template, why in (
            ("mygame", "default", "already exists and is not empty"),
            ("other", "no_such_template", "no template or example called 'no_such_template'"),
            ("other", dev.templates, project.NO_PROJECT),
            ("file", "default", f"vkm: could not make {where / 'file'}: "),
            ("file/mygame", "default", f"vkm: could not make {where / 'file' / 'mygame'}: "),
        ):
            with self.subTest(name=name, template=template):
                ran = vkm("new", where / name, "-t", template)
                self.assertEqual(ran.returncode, 1, ran.stdout)
                self.assertIn(why, ran.stdout)
                self.assertNotIn("Traceback", ran.stdout)
        self.assertEqual((where / "file").read_text(encoding="utf-8"), "mine")
        self.assertFalse((where / "other").exists())

    def test_a_copy_that_fails_leaves_nothing_half_made(self):
        where = _vkm.scratch("new_fails")
        template = where / "template"
        shutil.copytree(engine.development().templates / "default", template)
        # The copy makes all the rest before it says that it could not follow this one.
        gone = template / "assets" / "gone.png"
        with contextlib.suppress(OSError):
            gone.symlink_to(where / "gone.png")
        if not gone.is_symlink():
            self.skipTest("no link was made, which Windows may refuse")
        (where / "empty").mkdir()
        for name in ("mygame", "empty"):
            with self.subTest(name):
                ran = vkm("new", where / name, "-t", template)
                self.assertEqual(ran.returncode, 1, ran.stdout)
                self.assertIn(f"vkm: could not make {where / name}: ", ran.stdout)
        self.assertFalse((where / "mygame").exists())
        self.assertEqual(list((where / "empty").iterdir()), [], "the folder that was there before")

    def test_a_copy_that_is_stopped_leaves_nothing_half_made(self):
        dest = _vkm.scratch("new_stopped") / "mygame"

        def copy_half(_template, _made_from, into):
            into.mkdir()
            (into / "half").touch()
            # As the editor's Stop does.
            if os.name == "nt":
                self.assertTrue(shell.set_stop_event(os.getpid()), "vkm listens for no stop")
            else:
                os.kill(os.getpid(), signal.SIGTERM)
            for _ in range(500):
                time.sleep(0.01)

        # As vkm's main() hears it.
        self.addCleanup(signal.signal, signal.SIGTERM, signal.signal(signal.SIGTERM, lambda *_: sys.exit(143)))
        with mock.patch.object(project, "copy_project", copy_half), self.assertRaises((KeyboardInterrupt, SystemExit)):
            project.cmd_new(types.SimpleNamespace(name=str(dest), template="default"))
        self.assertFalse(dest.exists())

    def test_a_project_is_not_copied_into_itself(self):
        game = _vkm.scratch("new_inside") / "game"
        self.assertEqual(vkm("new", game).returncode, 0)
        inside = described(game).folders.scenes / "copy"
        ran = vkm("new", inside, "-t", game)
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn(f"vkm: '{inside}' is inside '{game}', the project to copy", ran.stdout)
        self.assertFalse(inside.exists())

    def test_a_copy_of_an_example_links_the_manual_on_the_web(self):
        where = _vkm.scratch("new_example")
        dev = engine.Engine(engine.development().file)
        examples = {readme.parent.name: readme for readme in dev.examples.glob("*/README.md")}
        # Each README on the default template, because the art of an example is large.
        small = where / "small"
        for name, readme in examples.items():
            shutil.copytree(dev.templates / "default", small / name)
            shutil.copy(readme, small / name)
        dev.said["examples"] = str(small)
        # A listener stays until this program ends, and would answer the stop of another test too.
        deaf = mock.patch.object(project, "listen_for_stop")
        for name in examples:
            with self.subTest(name), contextlib.redirect_stdout(io.StringIO()), mock.patch.object(project, "development", lambda: dev), deaf:
                self.assertEqual(project.cmd_new(types.SimpleNamespace(name=where / name, template=name)), 0)
                self.assertNotIn("](../../", (where / name / "README.md").read_text(encoding="utf-8"))
        self.assertEqual(
            project.on_the_web("[a](../../docs/net/using.md#running-one) [b](../../docs/getting-started.md) [c](#play)"),
            f"[a]({project.MANUAL}net/using/#running-one) [b]({project.MANUAL}) [c](#play)"
        )

    def test_doctor_reads_the_project_it_is_given_and_flags_what_the_game_would_refuse(self):
        checked = _vkm.scratch("doctor") / "checked"
        self.assertEqual(vkm("new", checked).returncode, 0)
        ran = vkm("doctor", described(checked).folders.scenes)
        self.assertIn("project checked", ran.stdout)
        self.assertIn(f"[ok] directory     {checked}", ran.stdout)
        self.assertIn("[--] module", ran.stdout)
        self.assertIn("[ok] entry scene   scenes/main.json", ran.stdout)

        version = engine.development().version
        major, minor, patch = version.split(".")
        patched = f"{major}.{minor}.{int(patch) + 1}"
        moved = f"{major}.{int(minor) + 1}.0"
        for changed, said, problems in (
            ({"engineVersion": patched}, f"[ok] made for      engine {patched}, which this", 0),
            ({"engineVersion": moved}, f"[!!] made for      engine {moved}, which this", 1),
            ({"engineVersion": version, "entryScene": None}, "[!!] entry scene   none: the game has no world to open", 1),
        ):
            with self.subTest(said):
                rewrite(checked, **changed)
                ran = vkm("doctor", checked)
                self.assertIn(said, ran.stdout)
                self.assertEqual((ran.returncode, ran.stdout.count("[!!]")), (problems, problems), ran.stdout)
        self.assertIn("-> name one in the project's settings, or Save As in the editor", ran.stdout)

    def test_update_moves_a_project_to_this_engine_and_drops_the_module_built_for_the_last(self):
        moved = _vkm.scratch("update") / "moved"
        self.assertEqual(vkm("new", moved).returncode, 0)
        version = engine.development().version
        major, minor, _ = version.split(".")
        old = f"{major}.{int(minor) + 1}.0"
        # The engine reads a font as its file's path alone.
        fonts = [{"name": "title", "file": "assets/fonts/title.ttf"}]
        rewrite(moved, engineVersion=old, fonts=fonts)
        before = described(moved)
        kept = before.folders.sources / "kept.cpp"
        for path in (before.module, kept):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("x")

        ran = vkm("update", before.folders.scenes)
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertIn(f"is made for {version} now, not {old}", ran.stdout)
        changes = re.search(r"under Breaking in (.+)$", ran.stdout, re.MULTILINE)
        self.assertIsNotNone(changes, ran.stdout)
        self.assertTrue(Path(changes[1]).is_file(), changes[1])
        now = described(moved)
        self.assertEqual((now.made_for, now.name), (version, "moved"))
        self.assertFalse(now.folders.bin.exists())
        self.assertTrue(kept.is_file())
        self.assertIn("[ok] made for      " + version, vkm("doctor", moved).stdout)
        # A setting that it cannot read is warned of and left as it is.
        self.assertRegex(ran.stdout, r"(?m)^  warning: .*'fonts\.0'")
        self.assertEqual(json.loads((moved / "project.json").read_text(encoding="utf-8"))["fonts"], fonts)

        # A project that is already made for this engine keeps its module.
        now.module.parent.mkdir(parents=True)
        now.module.write_text("x")
        again = vkm("update", moved)
        self.assertEqual(again.returncode, 0, again.stdout)
        self.assertIn(f"is made for this engine, {version}, already", again.stdout)
        self.assertTrue(now.module.is_file())

    def test_a_build_tree_made_for_another_folder_engine_or_compiler_is_named_so_build_starts_it_over(self):
        where = _vkm.scratch("tree")
        tree = where / "game" / "build" / "development"
        tree.mkdir(parents=True)
        package_dir = where / "engine" / "lib" / "cmake" / "vkmEngine"
        compiler = where / "tools" / "g++"
        configure = [f"-DvkmEngine_DIR={package_dir}"]
        remembered = {"vkmEngine_DIR": "the engine in"}

        def configured(home, engine_dir, cxx):
            (tree / "CMakeCache.txt").write_text(
                "# This is the CMakeCache file.\n"
                "//The directory containing a CMake configuration file for vkmEngine.\n"
                f"vkmEngine_DIR:PATH={engine_dir}\n"
                f"CMAKE_CXX_COMPILER:FILEPATH={cxx}\n"
                f"CMAKE_HOME_DIRECTORY:INTERNAL={home}\n",
                encoding="utf-8"
            )
            return build.configured_for_another(tree, where / "game", configure, str(compiler), remembered)

        self.assertIsNone(configured(where / "game", package_dir, compiler))
        with self.subTest("the same folder, named through a link"):
            link = where / "link"
            with contextlib.suppress(OSError):
                link.symlink_to(where / "game", target_is_directory=True)
            if not link.is_dir():
                self.skipTest("no link was made, which Windows may refuse")
            self.assertIsNone(configured(link, package_dir, compiler))
        original = where / "original"
        self.assertEqual(configured(original, package_dir, compiler), f"the sources in {original}")
        moved = where / "old_engine" / "lib" / "cmake" / "vkmEngine"
        self.assertEqual(configured(where / "game", moved, compiler), f"the engine in {moved}")
        other = where / "tools" / "clang++"
        self.assertEqual(configured(where / "game", package_dir, other), f"the compiler {other}")
        self.assertIsNone(build.configured_for_another(where / "none", where / "game", configure, None, remembered))

    def test_a_project_named_in_any_script_reads_and_prints_whatever_the_systems_code_page(self):
        named = _vkm.scratch("utf8") / "named"
        self.assertEqual(vkm("new", named).returncode, 0)
        name = "\u041a\u0443\u0442\u0438\u044f"  # Cyrillic, which a Windows code page such as 1252 does not hold
        # As the engine writes it, in UTF-8 and not escaped.
        rewrite(named, name=name)

        # Make Python read files and print in the system's code page, as on Windows. Here that is the C locale's, ASCII.
        locale = {"LC_ALL": "C", "PYTHONUTF8": "0", "PYTHONCOERCECLOCALE": "0"}
        ran = vkm("doctor", named, env=locale)
        self.assertIn(f"project {name}", ran.stdout)
        self.assertNotIn("Traceback", ran.stdout)

    def test_describe_names_the_folders_the_tools_make_and_the_module_as_the_build_does(self):
        made = layout()
        lines = (_vkm.TOOLS / "generated.txt").read_text(encoding="utf-8").splitlines()
        listed = tuple(line.strip().strip("/") for line in lines if line.strip() and not line.startswith("#"))
        self.assertEqual(made.generated, listed)
        # As vkm_add_gameplay_module names them.
        recipe = (_vkm.ENGINE / "cmake" / "gameplay_module.cmake").read_text(encoding="utf-8")
        sources = re.search(r"\$\{CMAKE_CURRENT_SOURCE_DIR\}/(\w+)/\*\.cpp", recipe)
        modules = re.search(r"set\(_dir \$\{CMAKE_CURRENT_SOURCE_DIR\}/(\w+)\)", recipe)
        self.assertIsNotNone(sources, "gameplay_module.cmake's sources")
        self.assertIsNotNone(modules, "gameplay_module.cmake's module folder")
        self.assertEqual(made.folders.sources, made.root / sources.group(1))
        self.assertEqual(made.folders.bin, made.root / modules.group(1))
        self.assertEqual(made.module, made.folders.bin / engine.development().module)

    @unittest.skipIf(os.name == "nt", "Windows has no glibc")
    def test_the_page_of_an_sdk_names_a_glibc_that_is_new_enough_for_its_programs(self):
        page = (_vkm.BUILD / "install" / "README.md").read_text(encoding="utf-8")
        named = re.search(r"glibc (\d+)\.(\d+) or newer", page)
        self.assertIsNotNone(named, page)
        # A binary holds the version of each function that it takes from glibc, such as GLIBC_2.34.
        taken = {version for file in package.binaries(engine.development().dir) for version in re.findall(rb"GLIBC_(\d+)\.(\d+)", file.read_bytes())}
        self.assertLessEqual(max(tuple(map(int, version)) for version in taken), tuple(map(int, named.groups())))

    def test_a_packages_engine_json_points_at_its_own_folders_names_the_games_programs_and_nothing_that_builds(self):
        where = _vkm.scratch("package_engine_json")
        programs = where / "shipping" / "bin"
        programs.mkdir(parents=True)
        said = {
            "name": "vkmEngine", "version": "2.0.0", "engine": "../..", "licenses": "../../licenses", "package": "../lib/cmake/vkmEngine",
            "tool": "../../vkm", "templates": "../../templates", "examples": "../../examples", "shippingEngine": ".", "tree": True,
            "hosts": {"runtime": "vkm_runtime", "server": "vkm_server"}, "module": "libgame.so", "shipping": True,
        }
        (programs / engine.ENGINE_FILE).write_text(json.dumps(said), encoding="utf-8")
        out = where / "Harbor-1.0-linux-x64"
        cooked = out / package.PACKAGE_ENGINE / layout().folders.cooked.name
        shipping = engine.Engine(programs / engine.ENGINE_FILE)
        written = package.package_engine_json(shipping, out / "bin", out, cooked, {"runtime": "Harbor"})
        self.assertEqual(written, {
            "name": "vkmEngine", "version": "2.0.0", "engine": "../engine", "engineCooked": f"../engine/{cooked.name}",
            "licenses": "../licenses", "project": "..", "tree": False, "hosts": {"runtime": "Harbor"}, "module": "libgame.so",
            "shipping": True,
        })

    def test_the_engines_package_list_carries_each_file_a_game_reads_by_path_and_none_only_the_editor_reads(self):
        tree = _vkm.ENGINE
        # Not built into the shipping engine (CMakeLists.txt, app/CMakeLists.txt).
        not_shipped = ("src/editor/", "src/backend/opengl/editor/", "src/pipeline/", "app/editor/", "app/cook/")
        sources = [
            f.read_text(encoding="utf-8", errors="replace")
            for top in ("src", "app")
            for f in sorted((tree / top).rglob("*"))
            if f.suffix in (".cpp", ".h") and not f.relative_to(tree).as_posix().startswith(not_shipped)
        ]
        roots = (tree / "src" / "engine" / "io" / "project" / "roots.h").read_text(encoding="utf-8")
        stated = {name: re.search(rf'\s{name}\s*=\s*"([^"]+)"', roots) for name in ("SHADERS_FOLDER", "EDITOR_PROGRAMS")}
        for name, found in stated.items():
            self.assertIsNotNone(found, f"roots.h's {name}")
        shaders, editor = (tree / stated["SHADERS_FOLDER"].group(1)), stated["EDITOR_PROGRAMS"].group(1)

        # One folder for each backend, without the editor's.
        programs = [f for f in sorted(shaders.rglob("*")) if f.is_file() and f.relative_to(shaders).parts[1:2] != (editor,)]
        # A package holds an asset of the engine's that the sources name and the table does not serve, and the license of each font the game reads cooked.
        made = layout()
        authored = made.part(made.folders.assets)
        assets = [f.relative_to(tree).as_posix() for f in sorted((tree / authored).rglob("*")) if f.is_file()]
        named = {a for a in assets if any(f'"{a}"' in text for text in sources)}
        table = json.loads((made.engine_package_list.parent / made.table.name).read_text(encoding="utf-8"))
        served = {row["name"].split(":", 1)[0] for row in table["assets"]}
        licenses = {a.rsplit("-", 1)[0] + "-LICENSE.txt" for a in named & served if a.endswith(".ttf")}

        # Each file is in the same place in a package as in the engine's folder.
        files, _ = package.package_files(made.engine_package_list)
        self.assertEqual(files, {f: f for f in files})
        self.assertEqual(set(files), {f.relative_to(tree).as_posix() for f in programs} | (named - served) | licenses)

        # Nothing that a game runs names or includes one of the editor's programs.
        self.assertFalse([text for text in sources if re.search(r'editorProgram\("', text)])
        for f in programs:
            self.assertNotRegex(f.read_text(encoding="utf-8", errors="replace"), rf'#include\s+"[^"]*{editor}/', f)

    def test_a_package_carries_of_the_engines_cooked_files_what_a_game_reads_and_none_only_the_editor_reads(self):
        tree = _vkm.ENGINE
        # The reader of each engine image, the UI font, the weather's sounds, and the stand-ins the renderer draws in every game.
        images = (tree / "src" / "engine" / "io" / "asset" / "engine_assets.h").read_text(encoding="utf-8")
        read = re.findall(r'\{"([^"]+)", TextureUsage::(\w+), EngineReader::(\w+)\}', images)
        self.assertTrue(read, "engine_assets.h's EngineImages")
        font = re.search(r'ENGINE_UI_FONT\s*=\s*"([^"]+)"', images)
        self.assertIsNotNone(font, "engine_assets.h's ENGINE_UI_FONT")
        stand_ins = re.search(r'namespace EngineStandIns \{(.*?)\} // namespace EngineStandIns', images, re.S)
        self.assertIsNotNone(stand_ins, "engine_assets.h's EngineStandIns")
        materials = re.findall(r'"([^"]+\.material)"', stand_ins.group(1))
        self.assertTrue(materials, "EngineStandIns's MATERIALS")
        model  = re.search(r'\bMODEL\s*=\s*"([^"]+)"', stand_ins.group(1))
        meshes = re.search(r'\bMESHES\s*=\s*(\d+)', stand_ins.group(1))
        self.assertTrue(model and meshes, "EngineStandIns's MODEL and MESHES")
        sounds = re.findall(r'"([^"]+\.flac)"', images)
        self.assertTrue(sounds, "the weather's sounds in engine_assets.h")
        drawn = materials + [f"{model.group(1)}:mesh{i}" for i in range(int(meshes.group(1)))]
        game = {(name, use) for name, use, reader in read if reader == "Game"} | {(name, "") for name in [font.group(1), *sounds, *drawn]}
        editor = {(name, use) for name, use, reader in read if reader == "Editor"}

        # The table cut for a package, beside the list.
        made = layout()
        _, cook = package.package_files(made.engine_package_list)
        table_file = made.part(made.table)
        table = json.loads((made.engine_package_list.parent / cook[table_file]).read_text(encoding="utf-8"))
        rows = {(row["name"], row.get("use", "")) for row in table["assets"]}
        self.assertEqual(rows, game)
        self.assertFalse(rows & editor)
        # Every file the list names is a row's cooked file or the cut table itself.
        files = [Path(part) for part in set(cook) - {table_file}]
        self.assertEqual({f.parent for f in files}, {Path(table_file).parent})
        self.assertEqual({f.stem for f in files}, {row["cooked"] for row in table["assets"]})
        self.assertEqual({Path(src).name for src in cook.values()} - {cook[table_file]}, {f.name for f in files})

    def test_a_game_on_windows_brings_the_cpp_runtime_that_a_library_of_its_own_needs(self):
        game = _vkm.scratch("cpp_runtime")
        system = game / "Windows" / "System32"
        system.mkdir(parents=True)
        # The runtime is there for the developer alone.
        for dll in (game / "voice.dll", system / "KERNEL32.dll", system / "VCRUNTIME140.dll"):
            dll.write_bytes(b"MZ")
        listed = "DLL Name: KERNEL32.dll\nDLL Name: VCRUNTIME140.dll\n"
        with mock.patch.object(package, "program", str), mock.patch.object(package, "capture", lambda _: (0, listed)), \
                mock.patch.dict(os.environ, SystemRoot=str(system.parent)):
            self.assertEqual(package.borrowed_on_windows(game), ["voice.dll -> VCRUNTIME140.dll"])
            shutil.copy2(system / "VCRUNTIME140.dll", game)
            self.assertEqual(package.borrowed_on_windows(game), [])

    def test_a_packaged_executable_is_called_by_the_games_name_alone(self):
        block = package.version_resource("Harbor", "1.2", "harbor.exe")
        # The description, the internal name and the product's name. Task Manager and the taskbar show the description.
        self.assertIn("FileDescription\0".encode("utf-16-le"), block)
        self.assertEqual(block.count("Harbor".encode("utf-16-le")), 3)
        self.assertNotIn("Comments\0".encode("utf-16-le"), block)

    def test_the_cook_shows_its_steps_and_every_warning_with_or_without_a_category(self):
        def shown(line):
            return project.cook_says(line, steps=True)

        self.assertEqual(shown("[2026-11-29 01:00:00.000] [VKM-COOK] [COOK] [INFO] 3 meshes\n"), "  3 meshes")
        self.assertEqual(shown("[t] [VKM-COOK] [IMPORT] [WARNING] a.fbx: no normals"), "  warning: a.fbx: no normals")
        self.assertEqual(shown("[t] [VKM-COOK] [ERROR] said with no category"), "  error: said with no category")
        self.assertIsNone(shown("[t] [VKM-COOK] [IMPORT] [INFO] read a.fbx"))
        self.assertIsNone(shown("[t] [VKM-COOK] [INFO] [WARNING] a message that opens in brackets"))
        self.assertIsNone(shown("what a program printed itself"))

    def test_clean_deletes_what_the_tools_wrote_and_all_of_it_with_all(self):
        tidy = _vkm.scratch("clean") / "tidy"
        self.assertEqual(vkm("new", tidy).returncode, 0)
        # The editor keeps a person's state in that person's own folder.
        self.assertNotIn("editor_settings", (tidy / ".gitignore").read_text(encoding="utf-8"))
        made = described(tidy)
        # Every file outside the folders the tools make.
        users = [f for f in sorted(tidy.rglob("*")) if f.is_file() and not any(tidy / name in f.parents for name in made.generated)]
        self.assertTrue(users)
        for name in made.generated:
            (tidy / name / "x").parent.mkdir(parents=True, exist_ok=True)
            (tidy / name / "x").write_text("x")
        packages = made.folders.dist

        ran = vkm("clean", tidy)
        self.assertEqual(ran.returncode, 0, ran.stdout)
        for name in made.generated:
            self.assertEqual((tidy / name).exists(), tidy / name == packages, name)
        self.assertIn(f"{made.part(packages)}/ is kept", ran.stdout)

        ran = vkm("clean", tidy, "--all")
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertFalse(packages.exists())
        for part in users:
            self.assertTrue(part.exists(), made.part(part))


if __name__ == "__main__":
    _vkm.needs_the_build_vkm_drives()
    _vkm.main()
