"""vkm's commands that need no compiler."""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import types
import unittest
from pathlib import Path
from unittest import mock

import _vkm
from _vkm import vkm

from vkmcli import build, doctor, engine, package, project, toolchain  # noqa: E402 - _vkm put tools/ on the path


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
    def test_version_names_the_engine_it_drives(self):
        dev = engine.development()
        ran = vkm("--version")
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertEqual(ran.stdout.strip(), f"vkm for {dev.name} {dev.version} at {_vkm.ENGINE}")
        self.assertRegex(dev.version, r"^\d+\.\d+\.\d+$")

    def test_an_unknown_command_is_refused(self):
        ran = vkm("frobnicate")
        self.assertNotEqual(ran.returncode, 0)
        self.assertIn("invalid choice: 'frobnicate'", ran.stdout)

    def test_a_folder_that_is_no_project_is_refused_saying_so(self):
        empty = _vkm.scratch("not_a_project")
        for command in ("cook", "build", "clean", "doctor"):
            ran = vkm(command, empty)
            self.assertIn(project.NO_PROJECT, ran.stdout, command)
            self.assertNotIn("Traceback", ran.stdout, command)
            # Doctor checks the engine anyway.
            if command != "doctor":
                self.assertEqual(ran.returncode, 1, ran.stdout)

    def test_a_path_that_does_not_exist_is_refused_and_never_taken_for_the_project_around_it(self):
        game = _vkm.scratch("no_such_path") / "game"
        self.assertEqual(vkm("new", game).returncode, 0)
        # What follows `--` is a path, also when it looks like an option.
        for command in (("cook", "gone"), ("build", "--", "-DNAME=ON"), ("doctor", "scenes/gone.json"), ("new", "copy", "-t", "./gone")):
            ran = vkm(*command, cwd=game)
            self.assertIn(f"'{game / command[-1]}' does not exist", ran.stdout, command)
            # Doctor checks the engine anyway.
            if command[0] != "doctor":
                self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertFalse((game / "copy").exists())

    def test_a_project_file_that_does_not_read_stops_every_command_and_is_the_one_thing_to_mend(self):
        game = _vkm.scratch("unread") / "game"
        self.assertEqual(vkm("new", game).returncode, 0)
        file = game / "project.json"
        file.write_text(file.read_text(encoding="utf-8").replace("{", "{,", 1), encoding="utf-8")
        for command in ("cook", "doctor"):
            ran = vkm(command, game)
            self.assertEqual(ran.returncode, 1, ran.stdout)
            self.assertIn(f"vkm: {file} does not read; mend it by hand", ran.stdout, command)
            self.assertNotIn(project.NO_PROJECT, ran.stdout, command)

    def test_new_copies_a_template_named_or_by_path_under_the_folder_name_and_refuses_a_folder_in_use(self):
        where = _vkm.scratch("new")
        dev = engine.development()
        ran = vkm("new", where / "mygame")
        self.assertEqual(ran.returncode, 0, ran.stdout)
        made = described(where / "mygame")
        self.assertEqual(made.name, "mygame")
        self.assertEqual(made.made_for, dev.version)
        for part in ("CMakeLists.txt", ".gitignore", "src/module.cpp", "scenes/main.json"):
            self.assertTrue((where / "mygame" / part).is_file(), part)

        by_path = vkm("new", where / "by_path", "-t", dev.templates / "default")
        self.assertEqual(by_path.returncode, 0, by_path.stdout)
        self.assertEqual(described(where / "by_path").name, "by_path")
        here = vkm("new", where / "from_here", "-t", ".", cwd=where / "mygame")
        self.assertEqual(here.returncode, 0, here.stdout)

        again = vkm("new", where / "mygame")
        self.assertEqual(again.returncode, 1)
        self.assertIn("already exists and is not empty", again.stdout)
        unknown = vkm("new", where / "other", "-t", "no_such_template")
        self.assertEqual(unknown.returncode, 1)
        self.assertIn("no template or example called 'no_such_template'", unknown.stdout)
        no_project = vkm("new", where / "other", "-t", dev.templates)
        self.assertEqual(no_project.returncode, 1)
        self.assertIn(project.NO_PROJECT, no_project.stdout)
        self.assertFalse((where / "other").exists())

    def test_new_says_why_it_can_make_no_folder(self):
        where = _vkm.scratch("new_no_folder")
        (where / "file").write_text("mine", encoding="utf-8")
        for name in ("file", "file/mygame"):
            with self.subTest(name):
                ran = vkm("new", where / name)
                self.assertEqual(ran.returncode, 1, ran.stdout)
                self.assertIn(f"vkm: could not make {where / name}: ", ran.stdout)
                self.assertNotIn("Traceback", ran.stdout)
        self.assertEqual((where / "file").read_text(encoding="utf-8"), "mine")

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
        for name in examples:
            with self.subTest(name), contextlib.redirect_stdout(io.StringIO()), mock.patch.object(project, "development", lambda: dev):
                self.assertEqual(project.cmd_new(types.SimpleNamespace(name=where / name, template=name)), 0)
                self.assertNotIn("](../../", (where / name / "README.md").read_text(encoding="utf-8"))
        self.assertEqual(
            project.on_the_web("[a](../../docs/net/using.md#running-one) [b](../../docs/getting-started.md) [c](#play)"),
            f"[a]({project.MANUAL}net/using/#running-one) [b]({project.MANUAL}) [c](#play)"
        )

    def test_new_says_a_way_into_the_project_that_the_systems_shell_takes(self):
        for name in ("my game", "R&D"):
            with self.subTest(name):
                ran = vkm("new", _vkm.scratch("new_way") / name)
                way = re.search(r"^  (cd .+)$", ran.stdout, re.MULTILINE)
                self.assertIsNotNone(way, ran.stdout)
                self.assertEqual(subprocess.run(way.group(1), shell=True).returncode, 0, way.group(1))

    def test_new_leaves_out_what_the_tools_made_in_the_template_and_copies_a_folder_of_that_name_deeper_down(self):
        where = _vkm.scratch("new_generated")
        self.assertEqual(vkm("new", where / "template").returncode, 0)
        template = described(where / "template")
        for name in template.generated:
            for folder in (template.root / name, template.folders.assets / name):
                folder.mkdir(parents=True, exist_ok=True)
                (folder / "left.txt").write_text("", encoding="utf-8")
        ran = vkm("new", where / "copy", "-t", template.root)
        self.assertEqual(ran.returncode, 0, ran.stdout)
        copy = described(where / "copy")
        for name in template.generated:
            self.assertFalse((copy.root / name / "left.txt").exists(), name)
            self.assertTrue((copy.folders.assets / name / "left.txt").is_file(), name)

    def test_a_copy_of_a_project_leaves_its_history_behind_and_keeps_what_it_ignores(self):
        where = _vkm.scratch("new_history")
        self.assertEqual(vkm("new", where / "first").returncode, 0)
        (where / "first" / ".git").mkdir()
        (where / "first" / ".git" / "config").write_text("[remote]\n", encoding="utf-8")
        # A submodule's is a file.
        (where / "first" / "library").mkdir()
        (where / "first" / "library" / ".git").write_text("gitdir: ../.git/modules/library\n", encoding="utf-8")
        ignored = "/build/\n/secrets/\n"
        (where / "first" / ".gitignore").write_text(ignored, encoding="utf-8")
        ran = vkm("new", where / "second", "-t", where / "first")
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertEqual(list((where / "second").rglob(".git")), [])
        self.assertEqual((where / "second" / ".gitignore").read_text(encoding="utf-8"), ignored)

    def test_doctor_reads_the_project_it_is_given(self):
        where = _vkm.scratch("doctor")
        self.assertEqual(vkm("new", where / "checked").returncode, 0)
        ran = vkm("doctor", described(where / "checked").folders.scenes)
        self.assertIn("project checked", ran.stdout)
        self.assertIn(f"[ok] directory     {where / 'checked'}", ran.stdout)
        self.assertIn("[--] module", ran.stdout)
        self.assertIn("[ok] entry scene   scenes/main.json", ran.stdout)

    def test_doctor_takes_an_engine_the_project_fits_and_flags_one_it_does_not(self):
        where = _vkm.scratch("doctor_version")
        moved_project = where / "moved"
        self.assertEqual(vkm("new", moved_project).returncode, 0)
        major, minor, patch = engine.development().version.split(".")

        def doctor_with(made_for: str) -> str:
            rewrite(moved_project, engineVersion=made_for)
            return vkm("doctor", moved_project).stdout

        patched = f"{major}.{minor}.{int(patch) + 1}"
        said = doctor_with(patched)
        self.assertIn(f"[ok] made for      engine {patched}, which this", said)
        self.assertNotIn("[!!]", said)
        moved = f"{major}.{int(minor) + 1}.0"
        said = doctor_with(moved)
        self.assertIn(f"[!!] made for      engine {moved}, which this", said)
        self.assertIn("1 problem(s)", said)

    def test_doctor_refuses_a_project_with_no_entry_scene_as_the_game_does(self):
        noentry = _vkm.scratch("doctor_no_entry") / "noentry"
        self.assertEqual(vkm("new", noentry).returncode, 0)
        rewrite(noentry, entryScene=None)
        ran = vkm("doctor", noentry)
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn("[!!] entry scene   none: the game has no world to open", ran.stdout)
        self.assertIn("-> name one in the project's settings, or Save As in the editor", ran.stdout)

    def test_update_moves_a_project_to_this_engine_and_drops_the_module_built_for_the_last(self):
        moved = _vkm.scratch("update") / "moved"
        self.assertEqual(vkm("new", moved).returncode, 0)
        version = engine.development().version
        major, minor, _ = version.split(".")
        old = f"{major}.{int(minor) + 1}.0"
        rewrite(moved, engineVersion=old)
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

        # A project that is already made for this engine keeps its module.
        now.module.parent.mkdir(parents=True)
        now.module.write_text("x")
        again = vkm("update", moved)
        self.assertEqual(again.returncode, 0, again.stdout)
        self.assertIn(f"is made for this engine, {version}, already", again.stdout)
        self.assertTrue(now.module.is_file())

    def test_update_warns_of_each_setting_it_cannot_read_and_keeps_it_and_new_has_none_to_warn_of(self):
        moved = _vkm.scratch("update_warns") / "moved"
        made = vkm("new", moved, answer=True)
        self.assertEqual((made.returncode, made.stderr), (0, ""))
        # The engine reads a font as its file's path alone.
        fonts = [{"name": "title", "file": "assets/fonts/title.ttf"}]
        rewrite(moved, engineVersion="0.0.1", fonts=fonts)
        ran = vkm("update", moved)
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertRegex(ran.stdout, r"(?m)^  warning: .*'fonts\.0'")
        self.assertEqual(json.loads((moved / "project.json").read_text(encoding="utf-8"))["fonts"], fonts)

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

    @unittest.skipIf(os.name == "nt", "the pinned compiler for Windows brings its headers")
    def test_a_build_that_fails_without_the_systems_c_headers_says_what_to_install_as_doctor_does(self):
        made = layout()
        pinned = engine.Engine(engine.development().file)
        pinned.said["pinned"] = True

        def said_with(header: Path) -> tuple:
            """Return what a build that fails says, and what doctor says, where `header` is the C library's."""
            built, checked = io.StringIO(), io.StringIO()
            with mock.patch.object(toolchain, "C_HEADER", header):
                with mock.patch.object(build, "tools_on_path"), mock.patch.object(build, "cmake_build", return_value=1):
                    with contextlib.redirect_stderr(built):
                        self.assertEqual(build.build_module(made, pinned), 1)
                with mock.patch.object(doctor, "development", lambda: pinned), contextlib.redirect_stdout(checked):
                    doctor.cmd_doctor(types.SimpleNamespace(project=made.root))
            return built.getvalue(), re.search(r"C headers +(.+)\n +-> (.+)", checked.getvalue())

        self.assertEqual(said_with(Path(__file__)), ("", None))
        built, checked = said_with(made.root / "none.h")
        self.assertIn("libc6-dev", built)
        self.assertEqual(built, "vkm: {}\n     {}\n".format(*checked.groups()))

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

    def test_the_builds_engine_json_says_all_vkm_reads_and_its_engine_is_this_tree(self):
        dev = engine.development()
        self.assertEqual(dev.file.resolve(), _vkm.BUILD / engine.PRIMARY_PROGRAMS.name / engine.ENGINE_FILE)
        self.assertEqual(dev.engine, _vkm.ENGINE)
        self.assertTrue(dev.tree)
        for name, member in vars(engine.Engine).items():
            if isinstance(member, property):
                with self.subTest(name), contextlib.redirect_stderr(io.StringIO()) as said:
                    try:
                        getattr(dev, name)
                    except SystemExit:
                        self.fail(said.getvalue())
        sources = "".join(f.read_text(encoding="utf-8") for f in sorted((_vkm.TOOLS / "vkmcli").glob("*.py")))
        for role in sorted(set(re.findall(r'host\("(\w+)"\)', sources))):
            with self.subTest(role):
                self.assertIn(role, dev.hosts)
                self.assertTrue((dev.dir / dev.hosts[role]).is_file(), role)

    def cooked_project(self, name):
        """Make a project as vkm_cook leaves it, with files that its package list does not name. Return its folder, its list, and what the list names."""
        art = _vkm.scratch(name) / "art"
        made = layout()
        scenes, prefabs, assets = (made.part(f) for f in (made.folders.scenes, made.folders.prefabs, made.folders.assets))
        cooked, table, package_list = (made.part(f) for f in (made.table.parent, made.table, made.package_list))
        # The cook's files are relative to the folder the list is in.
        listed = {
            "files": {
                "project.json": "project.json",
                f"{scenes}/main.json": f"{scenes}/main.json",
                f"{prefabs}/door.json": f"{prefabs}/door.json",
                f"{assets}/icon.png": f"{assets}/icon.png",
            },
            "cook": {
                f"{cooked}/00000000000000aa.vkmc": "00000000000000aa.vkmc",
                f"{cooked}/00000000000000bb.vkmc": "00000000000000bb.vkmc",
                table: "package.table",
            },
        }
        files = {
            "project.json": json.dumps({"name": "art", "icon": f"{assets}/icon.png"}),
            f"{scenes}/main.json": "{}",
            f"{prefabs}/door.json": "{}",
            f"{assets}/icon.png": "an icon",
            f"{assets}/art/wall.png": "the source of a reached image",
            f"{assets}/art/stone.png": "the source of an image no scene reaches",
            f"{assets}/notes/credits.txt": "a work file",
            "library/materials/0a.json": "{}",
            f"{cooked}/00000000000000aa.vkmc": "a mesh",
            f"{cooked}/00000000000000bb.vkmc": "the wall",
            f"{cooked}/00000000000000cc.vkmc": "the stone",
            table: "every row, the stone's among them",
            f"{cooked}/package.table": "the rows of what the game reaches",
            package_list: json.dumps(listed),
            f"{cooked}/pictures/0123.png": "a kept picture",
        }
        for path, text in files.items():
            (art / path).parent.mkdir(parents=True, exist_ok=True)
            (art / path).write_text(text, encoding="utf-8")
        return art, art / package_list, listed

    def test_a_package_carries_what_the_cook_lists_and_no_source_work_file_library_or_asset_the_game_does_not_reach(self):
        art, list_file, listed = self.cooked_project("package_list")
        out = art.parent / "out"
        with contextlib.redirect_stderr(io.StringIO()):
            package.copy_listed("the project's files", art, list_file, out)
        carried = sorted(f.relative_to(out).as_posix() for f in out.rglob("*") if f.is_file())
        self.assertEqual(carried, sorted([*listed["files"], *listed["cook"]]))
        # The table is cut to what the game reaches, under the name the runtime reads.
        made = layout()
        self.assertEqual((out / made.part(made.table)).read_text(encoding="utf-8"), "the rows of what the game reaches")

    def test_a_project_whose_name_leaves_nothing_for_a_file_is_not_packaged_and_nothing_is_built_for_it(self):
        where = _vkm.scratch("package_unnamed")
        self.assertEqual(vkm("new", where / "game").returncode, 0)
        rewrite(where / "game", name="???")
        ran = vkm("package", where / "game", "--development")
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn("vkm: '???' holds nothing that a file's name can", ran.stdout)
        self.assertFalse(described(where / "game").folders.build.exists())

    def test_the_package_list_is_read_as_the_cook_wrote_it_and_one_missing_or_unread_stops_the_package_naming_it(self):
        _, list_file, listed = self.cooked_project("package_list_read")
        self.assertEqual(package.package_files(list_file), (listed["files"], listed["cook"]))

        unread = ("{ not json", {"files": ["project.json"]}, {"files": {"project.json": 1}, "cook": {}}, {"files": listed["files"]})
        for text in (t if isinstance(t, str) else json.dumps(t) for t in unread):
            list_file.write_text(text, encoding="utf-8")
            said = io.StringIO()
            with contextlib.redirect_stderr(said), self.assertRaises(SystemExit) as stopped:
                package.package_files(list_file)
            self.assertEqual(stopped.exception.code, 1)
            self.assertIn(str(list_file), said.getvalue())
            self.assertIn("cook the project again", said.getvalue())
        list_file.unlink()
        said = io.StringIO()
        with contextlib.redirect_stderr(said), self.assertRaises(SystemExit):
            package.package_files(list_file)
        self.assertIn(f"{list_file} does not read", said.getvalue())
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
        # The reader of each engine image, the UI font, and the stand-ins the renderer draws in every game.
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
        drawn = materials + [f"{model.group(1)}:mesh{i}" for i in range(int(meshes.group(1)))]
        game = {(name, use) for name, use, reader in read if reader == "Game"} | {(name, "") for name in [font.group(1), *drawn]}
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
