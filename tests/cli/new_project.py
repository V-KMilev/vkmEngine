"""A project from `vkm new` builds, cooks and packages into a game that can be given to a player."""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import tarfile
import time
import unittest
import zipfile
from pathlib import Path

import _vkm
from _vkm import vkm

from vkmcli import build, engine, package, project, toolchain  # noqa: E402 - _vkm put tools/ on the path
from vkmcli.shell import EXE, megabytes, platform_tag  # noqa: E402

# The project and its folder. Cyrillic, which a Windows code page such as 1252 does not hold.
NAME = "\u041a\u0443\u0442\u0438\u044f"
GAME = NAME + EXE  # named by the package after the project


def listing(folder):
    """Return every file under `folder`, hidden ones too, with its size."""
    return sorted((f.relative_to(folder).as_posix(), f.stat().st_size) for f in folder.rglob("*") if f.is_file())


def described(folder) -> project.Project:
    """Return the project at `folder` as the engine reads it."""
    with contextlib.redirect_stdout(io.StringIO()):
        return project.describe(folder)


def packaged(ran):
    """Return the folder that a `vkm package` run put the game in, which is all it prints on stdout, or None when it gave no answer."""
    answer = ran.stdout.strip()
    return Path(answer) if answer else None


class NewProject(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.where = _vkm.scratch("new_project")
        cls.project = cls.where / NAME
        started = time.monotonic()
        cls.packaging = ("package", cls.project, "--development", "--archive", "-j", "4")
        cls.steps = [
            vkm("new", cls.project),
            vkm("build", cls.project, "-j", "4"),
            vkm("cook", cls.project),
            vkm(*cls.packaging, answer=True),
        ]
        took = time.monotonic() - started
        print(f"\nvkm new, build, cook and package: {took:.1f} s (the target: a game in under a minute)")
        cls.package = packaged(cls.steps[-1])
        cls.engine = engine.development()

    def programs(self) -> Path:
        """Return the package's folder of programs, named as the engine's own is."""
        return self.package / self.engine.dir.name

    def test_each_step_succeeds(self):
        for ran in self.steps:
            self.assertEqual(ran.returncode, 0, ran.stderr or ran.stdout)
        made = described(self.project)
        for built in (made.module, made.table, made.package_list):
            self.assertTrue(built.is_file(), built)

    def test_a_module_built_on_a_release_is_one_that_a_debugger_and_a_code_editor_read(self):
        # Every release is a Release build, whose own flags ask for no debug info. The engine of this tree may be of another type.
        released = engine.Engine(self.engine.file)
        released.said["buildType"] = "Release"
        self.assertEqual(vkm("new", self.where / "on_a_release").returncode, 0)
        made = described(self.where / "on_a_release")
        self.assertEqual(build.build_module(made, released, jobs=4), 0)
        self.assertIn(b".debug_line", made.module.read_bytes())
        listed = json.loads((build.tree(made, released) / "compile_commands.json").read_text(encoding="utf-8"))
        self.assertLessEqual(set(made.folders.sources.glob("*.cpp")), {Path(entry["file"]) for entry in listed})

    def test_the_package_answers_where_it_put_the_game(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        self.assertTrue(self.package.is_absolute())
        self.assertEqual(self.package, described(self.project).folders.dist / f"{NAME}-0.1.0-{platform_tag()}")
        self.assertTrue((self.programs() / GAME).is_file())

    def test_a_new_project_states_no_default_and_keeps_its_art_in_lfs(self):
        # The engine's first save would delete a key at its default, and the user would see a change to lines nobody touched.
        data = json.loads((self.project / "project.json").read_text(encoding="utf-8"))
        self.assertEqual(sorted(data), ["engineVersion", "entryScene", "name", "version"])
        self.assertIn("*.png filter=lfs", (self.project / ".gitattributes").read_text(encoding="utf-8"))
        generated = (_vkm.TOOLS / "generated.txt").read_text(encoding="utf-8")
        self.assertEqual((self.project / ".gitignore").read_text(encoding="utf-8"), generated)

    def test_the_package_carries_the_game_its_engine_and_what_it_plays(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        made = described(self.project)
        table = made.part(made.table)
        libraries = [lib.name for pattern in ("*.so*", "*.dll") for lib in self.engine.dir.glob(pattern)]
        self.assertTrue(libraries, "the engine's libraries")
        for program in (GAME, self.engine.module, engine.ENGINE_FILE, *libraries):
            self.assertTrue((self.programs() / program).exists(), program)
        if os.name != "nt":
            self.assertTrue(os.access(self.programs() / GAME, os.X_OK))
        # What the engine's cook listed.
        engine_files = {to for part in package.package_files(made.engine_package_list) for to in part}
        for part in engine_files:
            self.assertTrue((self.package / package.PACKAGE_ENGINE / part).is_file(), part)
        # The license of everything built into the game, the engine's own too.
        licenses = self.package / self.engine.licenses.name
        self.assertEqual(listing(licenses), listing(self.engine.licenses))
        self.assertTrue((licenses / f"{self.engine.name}.txt").is_file())
        # Beside the table there is each row's file and no other.
        rows = json.loads((self.package / table).read_text(encoding="utf-8"))["assets"]
        self.assertEqual(sorted(row["name"] for row in rows), [
            "assets/materials/Cube.material", "assets/materials/Floor.material", "assets/materials/default.material",
            "assets/meshes/cube.glb:mesh0", "assets/meshes/sphere.glb:mesh0",
        ])
        cooked = [f for f in (self.package / table).parent.iterdir() if f.name != Path(table).name]
        self.assertEqual(sorted(f.stem for f in cooked), sorted({row["cooked"] for row in rows}))

    def test_every_library_beside_the_game_has_its_license(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        texts = {f.stem: f.read_text(encoding="utf-8") for f in (self.package / self.engine.licenses.name).iterdir()}
        libraries = {f.name.split(".")[0] for f in self.programs().iterdir() if re.search(r"\.(so|dll)\b", f.name)}
        # The engine's license covers its own libraries, and the gameplay module is the game's own code. The text of GLFW is named for its folder, and every other for its library.
        own = {lib for lib in libraries if re.match("(lib)?vkm_", lib)} | {Path(self.engine.module).stem}
        brought = {"glfw" if "glfw" in lib else lib for lib in libraries - own}
        self.assertEqual(brought - set(texts), set())
        # GCC's license asks for the way to the source too.
        for lib in brought:
            if lib.startswith(("libstdc++", "libgcc")):
                source = r"GCC ([\d.]+) at https://gcc\.gnu\.org/pub/gcc/releases/gcc-\1/"
                self.assertRegex(texts[lib], f"^{self.engine.name} changes nothing in the source of {re.escape(lib)}, which is {source}")

    def test_the_packages_engine_json_says_where_its_engine_and_game_are_and_names_the_games_programs(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        said = json.loads((self.programs() / engine.ENGINE_FILE).read_text(encoding="utf-8"))
        # The engine's folder in a package has the shape of a project's.
        cooked = f"../{package.PACKAGE_ENGINE}/{described(self.project).folders.cooked.name}"
        self.assertEqual(
            (said["engine"], said["engineCooked"], said["project"], said["licenses"], said["tree"]),
            (f"../{package.PACKAGE_ENGINE}", cooked, "..", f"../{self.engine.licenses.name}", False),
        )
        self.assertEqual(said["hosts"], {"runtime": GAME})
        self.assertEqual((said["name"], said["version"], said["module"]), (self.engine.name, self.engine.version, self.engine.module))
        for building in ("package", "tool", "templates", "examples", "shippingEngine"):
            self.assertNotIn(building, said)

    def test_a_game_that_takes_players_is_packaged_with_its_server_and_one_that_does_not_without(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        hosted = self.where / "hosted"
        self.assertEqual(vkm("new", hosted).returncode, 0)
        with (described(hosted).folders.sources / "module.cpp").open("a", encoding="utf-8") as module:
            module.write("\nVKM_MODULE_ENTRY void vkmSetupNetwork(Vkm::Engine::GamePlayers&) {}\n")
        ran = vkm("package", hosted, "--development", "-j", "4", answer=True)
        self.assertEqual(ran.returncode, 0, ran.stderr)

        with_server = {"runtime": f"hosted{EXE}", "server": f"hosted-server{EXE}"}
        for game, name, hosts in ((packaged(ran), "hosted", with_server), (self.package, NAME, {"runtime": GAME})):
            with self.subTest(name):
                programs = game / self.engine.dir.name
                said = json.loads((programs / engine.ENGINE_FILE).read_text(encoding="utf-8"))
                self.assertEqual(said["hosts"], hosts)
                self.assertEqual({f.name for f in programs.glob(f"{name}*")}, set(hosts.values()))

    def test_a_title_and_a_version_that_no_file_can_have_still_name_a_package(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        file = self.project / "project.json"
        before = file.read_text(encoding="utf-8")
        titled = {**json.loads(before), "name": "Harbor: The Game?", "version": "1/2"}
        file.write_text(json.dumps(titled), encoding="utf-8")
        try:
            ran = vkm("package", self.project, "--development", "-j", "4", answer=True)
        finally:
            file.write_text(before, encoding="utf-8")
        self.assertEqual(ran.returncode, 0, ran.stderr)
        made = packaged(ran)
        self.assertEqual(made, self.package.parent / f"Harbor The Game-12-{platform_tag()}")
        self.assertTrue((made / self.engine.dir.name / ("Harbor The Game" + EXE)).is_file())

    def test_the_package_leaves_the_source_art_the_code_and_the_build_behind(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        made = described(self.project)
        for folder in (made.folders.sources, made.folders.build, made.folders.logs, made.folders.dist):
            self.assertFalse((self.package / made.part(folder)).exists(), folder)
        # Apart from its programs and licenses, only what the two cooks listed, the project's and the engine's.
        listed = {to for part in package.package_files(made.package_list) for to in part}
        listed |= {f"{package.PACKAGE_ENGINE}/{to}" for part in package.package_files(made.engine_package_list) for to in part}
        beside = (self.engine.dir.name, self.engine.licenses.name)
        carried = {f.relative_to(self.package).as_posix() for f in self.package.rglob("*") if f.is_file()}
        self.assertEqual({f for f in carried if Path(f).parts[0] not in beside} - listed, set())
        self.assertEqual([f.name for f in self.package.rglob("*.loaded.*")], [])
        self.assertFalse((self.programs() / self.engine.said["moduleStamp"]).exists(), "the editor's reload stamp")

    def test_the_package_says_how_big_the_projects_own_files_are(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        beside = (self.engine.dir.name, package.PACKAGE_ENGINE, self.engine.licenses.name)
        own = sum(size for file, size in listing(self.package) if Path(file).parts[0] not in beside)
        self.assertRegex(self.steps[-1].stderr, rf"project files, as its cook lists them \.\.\. [\d.]+ s, {re.escape(megabytes(own))}\n")

    def test_the_debug_info_is_split_out_beside_the_package(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        # On Windows vkm also finds the one beside the engine's compiler, so what the run says counts too.
        if not shutil.which("objcopy") and "no objcopy" in self.steps[-1].stderr:
            self.skipTest("no objcopy here, so the package keeps its debug info")
        symbols = self.package.parent / (self.package.name + "-symbols")
        self.assertTrue((symbols / f"{GAME}.debug").is_file())
        self.assertTrue((symbols / f"{self.engine.module}.debug").is_file())

    def archive(self) -> Path:
        return self.package.parent / (self.package.name + (".zip" if os.name == "nt" else ".tar.gz"))

    def test_the_archive_beside_the_package_holds_it(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        archive = self.archive()
        self.assertTrue(archive.is_file(), self.steps[-1].stderr)
        if os.name == "nt":
            with zipfile.ZipFile(archive) as z:
                names = z.namelist()
        else:
            with tarfile.open(archive) as t:
                names = t.getnames()
        self.assertIn(f"{self.package.name}/{self.engine.dir.name}/{GAME}", names)
        made = described(self.project)
        self.assertIn(f"{self.package.name}/{made.part(made.table)}", names)

    def test_the_archive_names_no_user_of_this_machine(self):
        if os.name == "nt":
            self.skipTest("a zip names no user")
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        with tarfile.open(self.archive()) as t:
            self.assertEqual({(file.uid, file.gid, file.uname, file.gname) for file in t}, {(0, 0, "root", "root")})

    def test_no_program_or_library_of_the_package_loads_from_the_folder_it_is_started_in(self):
        if os.name == "nt":
            self.skipTest("only on Linux does a binary carry a search path")
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        # Each binary loads the C library. One that looks in the folder it is started in finds this empty file, and fails.
        started_in = _vkm.scratch("started_in")
        (started_in / "libc.so.6").touch()
        for binary in (self.programs() / GAME, *self.programs().glob("*.so*")):
            with self.subTest(binary.name):
                loads = subprocess.run(["ldd", binary], cwd=started_in, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8")
                self.assertRegex(loads.stdout, r"libc\.so\.6 => /")

    def packaged_with_a_loader_that(self, script: str):
        """Package again, with a scene that only this run has and `script` in place of ldd, which the last check of a package calls. Return what vkm did, and the packages folder as it was before."""
        if os.name == "nt":
            self.skipTest("the stand-in is for ldd, which the check runs on Linux")
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        tools = _vkm.scratch("loader")
        (tools / "ldd").write_text("#!/bin/sh\n" + script + "\n", encoding="utf-8")
        (tools / "ldd").chmod(0o755)
        before = listing(self.package.parent)
        # A package carries every scene.
        scenes = described(self.project).folders.scenes
        mine = scenes / "this_run.json"
        shutil.copy2(scenes / "main.json", mine)
        try:
            path = f"{tools}{os.pathsep}{os.environ.get('PATH', '')}"
            return vkm(*self.packaging, env={"PATH": path}), before
        finally:
            mine.unlink()

    def test_a_package_that_fails_leaves_the_last_one_whole_and_none_half_made(self):
        borrows = "echo 'libelsewhere.so => /opt/elsewhere/libelsewhere.so (0x0)'"
        ran, before = self.packaged_with_a_loader_that(borrows)
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn("borrows libraries it does not carry", ran.stdout)
        self.assertEqual(listing(self.package.parent), before)

    def test_a_package_with_no_folder_to_go_into_says_so(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        # A file stands in the folder's place.
        packages = self.package.parent
        aside = packages.rename(self.where / "aside")
        packages.touch()
        try:
            ran = vkm(*self.packaging)
        finally:
            packages.unlink()
            aside.rename(packages)
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn(f"vkm: could not package {NAME}: ", ran.stdout)
        self.assertNotIn("Traceback", ran.stdout)
        self.assertNotIn("could not delete", ran.stdout)

    def test_a_package_whose_own_code_needs_a_library_it_does_not_carry_is_refused(self):
        module = described(self.project).module.name
        missing = "libmissing.so => not found"
        installed = "libinstalled.so.4 => /usr/lib/libinstalled.so.4 (0x0)"
        ran, _ = self.packaged_with_a_loader_that(f"case $1 in */{module}) echo '{missing}'; echo '{installed}';; esac")
        self.assertEqual(ran.returncode, 1, ran.stdout)
        self.assertIn(f"{module} -> libmissing.so (not found)", ran.stdout)
        self.assertIn(f"{module} -> libinstalled.so.4 (/usr/lib/libinstalled.so.4)", ran.stdout)

    def test_a_package_stopped_part_way_leaves_the_last_one_whole_and_none_half_made(self):
        # As the editor's Stop does, while the package waits for its last check.
        ran, before = self.packaged_with_a_loader_that("kill -TERM $PPID; sleep 2")
        self.assertEqual(ran.returncode, 143, ran.stdout)
        self.assertEqual(listing(self.package.parent), before)

    def test_what_a_killed_package_left_the_next_one_deletes(self):
        self.assertIsNotNone(self.package, self.steps[-1].stderr)
        left = self.package.parent / f".{self.package.name}.partial" / self.package.name / self.engine.dir.name
        left.mkdir(parents=True)
        (left / GAME).write_text("half")
        ran = vkm(*self.packaging)
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertIn("a stopped run left half made", ran.stdout)
        self.assertEqual([f.name for f in self.package.parent.iterdir() if f.name.startswith(".")], [])
        self.assertTrue((self.programs() / GAME).stat().st_size > len("half"))

    def make_the_first_change(self, source: Path):
        """Change `source` as docs/getting-started.md tells a newcomer to, so the page's own code is what builds."""
        page = (_vkm.ENGINE / "docs" / "getting-started.md").read_text(encoding="utf-8")
        change = page.split("\n## Change the code\n")[1].split("\n## ")[0]
        include, hook = re.findall(r"```cpp\n(.*?)```", change, re.DOTALL)
        before, _, after = source.read_text(encoding="utf-8").partition(hook.splitlines()[0])
        self.assertTrue(after, "the page changes a hook that the template does not have")
        source.write_text(include + before + hook + after.split("\n}\n", 1)[1], encoding="utf-8")

    def test_a_copied_project_builds_its_own_code_and_leaves_the_original_alone(self):
        self.assertEqual(self.steps[1].returncode, 0, self.steps[1].stdout)
        copy = self.where / "copy"
        shutil.rmtree(copy, ignore_errors=True)
        # With its build tree, as a file manager would.
        shutil.copytree(self.project, copy, symlinks=True, ignore=shutil.ignore_patterns(self.package.parent.name))
        original = described(self.project).module
        built = original.stat().st_mtime_ns
        self.make_the_first_change(described(copy).folders.sources / "game.cpp")

        ran = vkm("build", copy, "-j", "4")
        self.assertEqual(ran.returncode, 0, ran.stdout)
        self.assertIn(f"was configured for the sources in {self.project}; starting it over", ran.stdout)
        self.assertGreater(described(copy).module.stat().st_mtime_ns, built)
        self.assertEqual(original.stat().st_mtime_ns, built)


if __name__ == "__main__":
    _vkm.needs_the_build_vkm_drives()
    # A test downloads nothing.
    if not all(tool.present() for tool in toolchain.build_tools(engine.development())):
        _vkm.skip("the pinned CMake and Ninja are not fetched yet (`vkm toolchain`), and a test downloads nothing")
    _vkm.main()
