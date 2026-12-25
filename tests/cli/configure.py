"""What the engine's configure says to a clone that cannot build, before it fetches a compiler for it."""

import re
import shutil
import subprocess
import unittest

import _vkm

POINTER = "version https://git-lfs.github.com/spec/v1\noid sha256:0\nsize 1\n"


def clone(name: str):
    """Return a new folder with what the engine's configure reads before it needs the libraries and the art."""
    root = _vkm.scratch(name)
    recipes = _vkm.ENGINE / "cmake"
    shutil.copytree(recipes, root / recipes.name)
    stated = re.findall(r"^vkm_stated\(\w+ (\S+)", (recipes / "stated.cmake").read_text(encoding="utf-8"), re.MULTILINE)
    for file in {"CMakeLists.txt", *stated}:
        (root / file).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(_vkm.ENGINE / file, root / file)
    return root


def configured(root) -> str:
    """Configure the clone at `root` and return what CMake said, in one line. The compiler is named, so that nothing is fetched."""
    ran = subprocess.run(
        ["cmake", "-S", str(root), "-B", str(root / "build"), "-DCMAKE_CXX_COMPILER=none"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        encoding="utf-8",
        errors="replace"
    )
    return " ".join(ran.stdout.split())


@unittest.skipUnless(shutil.which("cmake"), "no cmake on PATH")
class Configure(unittest.TestCase):
    def test_a_clone_without_all_of_its_libraries_is_told_how_to_get_them(self):
        root = clone("configure_no_libraries")
        self.assertIn("git submodule update --init --recursive", configured(root))

        # An update that was not recursive leaves out only the libraries of a library.
        for library in (_vkm.ENGINE / "modules").iterdir():
            if library.is_dir():
                (root / "modules" / library.name).mkdir(parents=True)
                (root / "modules" / library.name / "CMakeLists.txt").touch()
        self.assertIn("git submodule update --init --recursive", configured(root))

    def test_a_clone_without_git_lfs_is_told_how_to_get_the_art(self):
        root = clone("configure_no_art")
        library = root / "modules" / "vkmPlatform" / "modules" / "glfw"
        library.mkdir(parents=True)
        (library / "CMakeLists.txt").touch()
        said = configured(root)
        self.assertNotIn("git lfs", said)

        art = root / "assets" / "meshes" / "cube.glb"
        art.parent.mkdir(parents=True)
        art.write_text(POINTER, encoding="utf-8")
        said = configured(root)
        self.assertIn(art.name, said)
        self.assertIn("git lfs install git lfs pull", said)


if __name__ == "__main__":
    _vkm.main()
