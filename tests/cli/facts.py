"""vkm states no fact that the engine owns. What it must state itself is compared here with the source that owns it."""

import json
import re
import unittest

import _vkm

from vkmcli import engine, package, play, project, shell, toolchain  # noqa: E402 - _vkm put tools/ on the path

VKMCLI = sorted((_vkm.TOOLS / "vkmcli").glob("*.py"))

# Names that only the engine states. vkm learns about a project from `vkm_cook --describe`, and about the programs from engine.json.
PROJECT_KEYS = ("engineVersion", "entryScene", "tickRate", "maxPlayers", "maxLag", "netPort", "splash", "fonts", "actions", "render", "icon")
PROJECT_FOLDERS = ("bin", "logs", "cooked", "dist", "src", "scenes")
NAMED_NOWHERE = ("project.json", "vkm_runtime", "vkm_server", "vkm_cook", "vkm_editor", "libgame", "game.dll", ".built")


class Facts(unittest.TestCase):
    def test_vkm_names_no_key_of_a_project_no_folder_of_one_and_no_program_or_module_of_the_engines(self):
        for source in VKMCLI:
            text = source.read_text(encoding="utf-8")
            with self.subTest(source.name):
                self.assertEqual(re.findall(r"""["'](?:%s)["']""" % "|".join(PROJECT_KEYS), text), [])
                # A key that belongs to another file, such as toolchain.json's "bin", is always read in brackets.
                self.assertEqual(re.findall(r"""(?<!\[)["'](?:%s)["']""" % "|".join(PROJECT_FOLDERS), text), [])
                self.assertEqual([name for name in NAMED_NOWHERE if name in text], [])

    def test_vkm_reads_the_cooks_lines_as_vkmlog_spells_its_levels_and_the_cook_its_category(self):
        logger = (_vkm.ENGINE / "modules" / "vkmLog" / "vkm_log" / "logger.h").read_text(encoding="utf-8")
        names = re.search(r"LEVEL_NAMES\[\]\s*=\s*\{([^}]*)\}", logger)
        self.assertIsNotNone(names, "vkmLog's LEVEL_NAMES")
        self.assertEqual(project.LEVELS, tuple(re.findall(r'"(\w+)"', names.group(1))))
        cook = (_vkm.ENGINE / "app" / "cook" / "main.cpp").read_text(encoding="utf-8")
        category = re.search(r'#define VKM_LOG_CATEGORY "(\w+)"', cook)
        self.assertIsNotNone(category, "the cook's VKM_LOG_CATEGORY")
        self.assertEqual(project.COOK_CATEGORY, category.group(1))

    def test_vkm_waits_for_the_line_that_the_server_says_once_it_serves(self):
        server = (_vkm.ENGINE / "app" / "server" / "main.cpp").read_text(encoding="utf-8")
        self.assertIn(f'LOG_INFO(\n        "{play.SERVING}', server)

    def test_the_first_pages_name_the_linux_that_a_release_is_built_on(self):
        workflow = (_vkm.ENGINE / ".github" / "workflows" / "build.yml").read_text(encoding="utf-8")
        built_on = re.search(r'linux = "ubuntu-([\d.]+)"', workflow)
        self.assertIsNotNone(built_on, "the runner that builds for Linux")
        for page in ("README.md", "docs/getting-started.md"):
            self.assertIn(f"no older than Ubuntu {built_on.group(1)},", (_vkm.ENGINE / page).read_text(encoding="utf-8"), page)

    def test_vkm_asks_by_the_event_that_a_program_of_the_engines_listens_for_on_windows(self):
        listens = (_vkm.ENGINE / "modules" / "vkmPlatform" / "vkm_platform" / "detail" / "stop_event.h").read_text(encoding="utf-8")
        self.assertIn('return L"{}" + std::to_wstring(pid);'.format(shell.STOP_EVENT.replace("\\", "\\\\")), listens)

    def test_the_entry_that_says_a_game_takes_players_is_the_one_the_engine_looks_up(self):
        loader = (_vkm.ENGINE / "src" / "engine" / "system" / "script" / "module" / "script_module.cpp").read_text(encoding="utf-8")
        self.assertIn(f'symbol("{package.NETWORK_ENTRY}")', loader)

    def test_the_changes_that_gccs_license_names_are_those_of_the_builder_of_the_pinned_gcc_for_windows(self):
        runtime = (_vkm.ENGINE / "cmake" / "compiler_runtime.cmake").read_text(encoding="utf-8")
        builder = re.search(r"changes at (https://github\.com/\w+/)", runtime)
        self.assertIsNotNone(builder, "whose changes are in the pinned GCC")
        pinned = json.loads(toolchain.TOOLCHAIN_FILE.read_text(encoding="utf-8"))
        self.assertTrue(pinned["windows-x64"]["gcc"]["url"].startswith(builder.group(1)))

    def test_a_modules_configure_refuses_another_minor_release_as_the_engine_does(self):
        # compatibleEngine (io/project/project.cpp) owns the rule. The configure runs before any of the engine's programs can, so it states the rule a second time.
        module = (_vkm.ENGINE / "cmake" / "gameplay_module.cmake").read_text(encoding="utf-8")
        check = module[module.index("function(vkm_check_engine_version"):module.index("endfunction()", module.index("function(vkm_check_engine_version"))]
        patterns = re.findall(r'string\(REGEX MATCH "([^"]+)" _(?:wanted|have)_minor', check)
        self.assertEqual(len(patterns), 2, "vkm_check_engine_version's two releases")
        release = re.compile(patterns[0].replace("\\\\", "\\"))

        def same(a, b):
            return release.match(a).group(0) == release.match(b).group(0)

        self.assertTrue(same("1.1.0", "1.1.7"))
        self.assertFalse(same("1.1.0", "1.2.0"))
        self.assertFalse(same("2.1.0", "1.1.0"))
        self.assertTrue(same("1.10.2", "1.10.0"))
        self.assertFalse(same("1.10.0", "1.1.0"))
        self.assertIn("COMPATIBILITY SameMinorVersion", (_vkm.ENGINE / "cmake" / "install.cmake").read_text(encoding="utf-8"))

    def test_a_new_project_keeps_every_kind_of_art_that_the_engine_reads_in_lfs(self):
        stated = [_vkm.ENGINE / "src" / "engine" / "io" / "asset" / "asset_names.h", _vkm.ENGINE / "modules" / "vkmAudio" / "vkm_audio" / "decode.h"]
        lists = re.findall(
            r"\b(?:(?:IMAGE|MODEL|FONT|DECODABLE)_EXTENSIONS|(?:HDR|TERRAIN)_EXTENSION)\s*=\s*([^;]*);",
            "\n".join(file.read_text(encoding="utf-8") for file in stated)
        )
        self.assertEqual(len(lists), 6, "the engine's lists of art")
        kept = (_vkm.ENGINE / "templates" / "default" / ".gitattributes").read_text(encoding="utf-8")
        self.assertEqual([kind for kind in re.findall(r'"(\.\w+)"', "".join(lists)) if f"*{kind} filter=lfs" not in kept], [])

    def test_the_largest_side_a_packages_icon_may_have_is_the_engines(self):
        header = (_vkm.ENGINE / "src" / "engine" / "io" / "project" / "project.h").read_text(encoding="utf-8")
        side = re.search(r"MAX_ICON_SIDE\s*=\s*(\d+)", header)
        self.assertIsNotNone(side)
        self.assertEqual(int(side.group(1)), package.MAX_ICON_SIDE)


if __name__ == "__main__":
    _vkm.main()
