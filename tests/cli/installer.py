"""install.sh replaces one engine with the next, from archives on this machine. install.ps1 writes to the user's registry, so only the CI runs it."""

import hashlib
import io
import os
import platform
import shutil
import subprocess
import tarfile
import unittest

import _vkm

INSTALLER = _vkm.TOOLS / "install" / "install.sh"


def archive_name(version: str) -> str:
    return f"vkmEngine-{version}-linux-x64-gcc"


class Machine:
    """A home folder, and a folder that serves the archives of the versions."""

    def __init__(self, name: str):
        root = _vkm.scratch(name)
        self.home = root / "home"
        self.served = root / "served"
        self.tools = root / "tools"
        for folder in (self.home, self.served, self.tools):
            folder.mkdir()
        self.data = self.home / ".local" / "share"
        self.engine = self.data / "vkmEngine"

    def install(self, version: str, refuse_to_move: bool = False, as_root: bool = False) -> subprocess.CompletedProcess:
        """Run the installer for `version`. With `refuse_to_move`, mv fails for that version's folder. With `as_root`, the user is root of a namespace that has no other user."""
        self.serve(version)
        mv = self.tools / "mv"
        refusal = f'case "$*" in *{archive_name(version)}*) exit 1 ;; esac\n' if refuse_to_move else ""
        mv.write_text(f'#!/bin/sh\n{refusal}exec {shutil.which("mv")} "$@"\n', encoding="utf-8")
        mv.chmod(0o755)
        return self.run(INSTALLER, {"VKM_VERSION": version, "VKM_DOWNLOADS": self.served.as_uri()}, ("unshare", "-r") if as_root else ())

    def uninstall(self) -> subprocess.CompletedProcess:
        """Run the uninstaller of the installed engine."""
        return self.run(self.engine / "uninstall.sh", {})

    def run(self, script, settings: dict, through: tuple = ()) -> subprocess.CompletedProcess:
        """Run `script` in this home, with `settings` in the environment, `through` another command if one is given."""
        return subprocess.run(
            [*through, "sh", str(script)],
            env={
                "HOME": str(self.home),
                "PATH": f"{self.tools}{os.pathsep}{os.environ['PATH']}",
                **settings
            },
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            encoding="utf-8",
            errors="replace"
        )

    def serve(self, version: str):
        """Serve an engine of one file, which holds its version."""
        file = self.served / f"{archive_name(version)}.tar.xz"
        with tarfile.open(file, mode="w:xz") as tar:
            info = tarfile.TarInfo(f"{archive_name(version)}/version")
            info.size = len(version)
            info.uid = info.gid = 1000  # whoever packed it
            tar.addfile(info, io.BytesIO(version.encode()))
        digest = hashlib.sha256(file.read_bytes()).hexdigest()
        (self.served / "SHA256SUMS").write_text(f"{digest}  {file.name}\n", encoding="utf-8")

    def installed(self) -> str:
        """Return the version of the installed engine, or an empty string for none."""
        version = self.engine / "version"
        return version.read_text(encoding="utf-8") if version.is_file() else ""

    def beside(self) -> list:
        """Return the folders that an install left beside the engine."""
        return sorted(path.name for path in self.data.glob("vkmEngine.*"))


class Installing(unittest.TestCase):
    def test_a_newer_engine_takes_the_place_of_the_one_installed(self):
        machine = Machine("installer_replaces")
        for version in ("1.0.0", "2.0.0"):
            run = machine.install(version)
            self.assertEqual(run.returncode, 0, run.stdout)
            self.assertEqual(machine.installed(), version)
            self.assertEqual(machine.beside(), [])

    def test_root_installs_the_engine_without_the_user_that_packed_it(self):
        if not shutil.which("unshare") or subprocess.run(["unshare", "-r", "true"], stderr=subprocess.DEVNULL).returncode:
            self.skipTest("this machine lets no user be root of a namespace")
        machine = Machine("installer_as_root")
        run = machine.install("1.0.0", as_root=True)
        self.assertEqual(run.returncode, 0, run.stdout)
        self.assertEqual(machine.installed(), "1.0.0")

    def test_an_engine_that_does_not_move_into_place_leaves_the_one_installed(self):
        machine = Machine("installer_puts_back")
        self.assertEqual(machine.install("1.0.0").returncode, 0)
        run = machine.install("2.0.0", refuse_to_move=True)
        self.assertNotEqual(run.returncode, 0, run.stdout)
        self.assertEqual(machine.installed(), "1.0.0")
        self.assertEqual(machine.beside(), [])

    def test_an_engine_a_stopped_install_left_aside_is_not_lost_to_the_next_that_fails(self):
        machine = Machine("installer_stopped")
        self.assertEqual(machine.install("1.0.0").returncode, 0)
        # An install that stopped between its two moves leaves this.
        machine.engine.rename(machine.engine.with_suffix(".old"))
        run = machine.install("2.0.0", refuse_to_move=True)
        self.assertNotEqual(run.returncode, 0, run.stdout)
        self.assertEqual(machine.installed(), "1.0.0")

    def test_an_install_while_another_runs_is_refused_and_touches_neither_engine_nor_the_other(self):
        machine = Machine("installer_one_at_a_time")
        self.assertEqual(machine.install("1.0.0").returncode, 0)
        # The other's folder beside the engine, as it holds it while it runs.
        running = machine.engine.with_suffix(".new")
        running.mkdir()
        run = machine.install("2.0.0")
        self.assertNotEqual(run.returncode, 0, run.stdout)
        self.assertIn("another install is running", run.stdout)
        self.assertEqual(machine.installed(), "1.0.0")
        self.assertEqual(machine.beside(), [running.name])

    def test_a_machine_without_xz_is_told_so_before_anything_is_downloaded(self):
        machine = Machine("installer_without_xz")
        for tool in ("sh", "uname", "curl", "tar", "sha256sum"):
            (machine.tools / tool).symlink_to(shutil.which(tool))
        settings = {"VKM_VERSION": "1.0.0", "VKM_DOWNLOADS": machine.served.as_uri(), "PATH": str(machine.tools)}
        run = machine.run(INSTALLER, settings)
        self.assertNotEqual(run.returncode, 0, run.stdout)
        self.assertEqual(run.stdout, "vkmEngine: xz is needed to unpack the engine\n")

    def test_an_uninstall_removes_what_a_stopped_install_left_beside_the_engine(self):
        machine = Machine("installer_removes")
        self.assertEqual(machine.install("1.0.0").returncode, 0)
        for left in (".new", ".old"):
            machine.engine.with_suffix(left).mkdir()
            (machine.engine.with_suffix(left) / "version").write_text("2.0.0", encoding="utf-8")
        run = machine.uninstall()
        self.assertEqual(run.returncode, 0, run.stdout)
        self.assertFalse(machine.engine.exists())
        self.assertEqual(machine.beside(), [])


if __name__ == "__main__":
    if (platform.system(), platform.machine()) != ("Linux", "x86_64"):
        _vkm.skip("install.sh installs on Linux on x86-64")
    _vkm.main()
