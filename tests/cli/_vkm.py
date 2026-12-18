"""What the tests of the project tool share. Each test file is a ctest (tests/CMakeLists.txt), and `main()` runs its tests."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
TOOLS = ENGINE / "tools"
VKM = TOOLS / "vkm.py"

sys.path.insert(0, str(TOOLS))
from vkmcli.engine import PRIMARY_PROGRAMS  # noqa: E402 - found on the path set just above

# Each path is resolved, as vkm resolves every folder it names, so a tree configured through a link compares as the same one.
PRIMARY = (ENGINE / PRIMARY_PROGRAMS.parent).resolve()
BUILD = Path(os.environ.get("VKM_TEST_BUILD", PRIMARY)).resolve()
SCRATCH = Path(os.environ.get("VKM_TEST_SCRATCH", BUILD / "test_scratch" / "cli")).resolve()


def skip(reason: str):
    """Exit because this machine cannot run the file's tests. ctest shows them as skipped."""
    print(f"SKIPPED: {reason}")
    sys.exit(77)


def needs_the_build_vkm_drives():
    """Skip the file unless this is the build vkm drives, the primary one of the engine's tree."""
    if BUILD != PRIMARY:
        skip(f"vkm drives {PRIMARY}, and this is {BUILD}")


def scratch(name: str) -> Path:
    """Return an empty folder for the test called `name`."""
    folder = SCRATCH / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    return folder


def vkm(*args, cwd: Path | None = None, env: dict | None = None, answer: bool = False) -> subprocess.CompletedProcess:
    """Run vkm as a user does. `env` adds to the environment, and with `answer` .stdout holds only vkm's answer and .stderr the rest."""
    return subprocess.run(
        [sys.executable, str(VKM), *map(str, args)],
        cwd=cwd,
        env={**os.environ, **env} if env else None,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE if answer else subprocess.STDOUT,
        encoding="utf-8",
        errors="replace"
    )


def main():
    """Run the calling file's tests."""
    program = unittest.main(module="__main__", exit=False, verbosity=2)
    sys.exit(0 if program.result.wasSuccessful() else 1)
