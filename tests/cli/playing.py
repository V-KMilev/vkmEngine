"""How vkm starts a server and its players, and how it stops what it started."""

import _thread
import contextlib
import io
import json
import os
import signal
import subprocess
import sys
import threading
import types
import unittest
from unittest import mock

import _vkm

from vkmcli import play, shell  # noqa: E402 - _vkm put tools/ on the path
from vkmcli.engine import PRIMARY_PROGRAMS  # noqa: E402

# Both programs. The server leaves a player that does not wait for it two seconds to come too early, and a player ends with 0 when the server had said that it serves.
HOST = """
import pathlib, sys, time
came    = pathlib.Path(__file__).with_name("came")
serving = pathlib.Path(__file__).with_name("serving")
if "--connect" in sys.argv:
    came.touch()
    sys.exit(0 if serving.exists() else 3)
print("booting", flush=True)
if "--port" in sys.argv:
    sys.exit(7)
end = time.monotonic() + 2.0
while time.monotonic() < end and not came.exists():
    time.sleep(0.01)
if not came.exists():
    serving.touch()
print("Serving 'game' at 60 Hz for up to 4 player(s)", flush=True)
time.sleep(60)
"""

# A server whose service manager stops vkm alone. It takes a moment to tell its players.
STOPPED = """
import os, pathlib, signal, sys, time
def leave(*_):
    time.sleep(0.5)
    pathlib.Path(__file__).with_name("goodbye").touch()
    sys.exit(0)
signal.signal(signal.SIGTERM, leave)
os.kill(os.getppid(), signal.SIGTERM)
time.sleep(60)
"""

# Listens for a stop as the engine's programs do (modules/vkmPlatform/vkm_platform/process/this_process.cpp), on Windows by an event whose name starts with the first argument. Its goodbye takes the seconds that the second one says.
LISTENING = """
import ctypes, os, pathlib, signal, sys, time
if os.name == "nt":
    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateEventW.restype = ctypes.c_void_p
    event = ctypes.c_void_p(kernel.CreateEventW(None, True, False, sys.argv[1] + str(os.getpid())))
else:
    signal.pthread_sigmask(signal.SIG_BLOCK, [signal.SIGTERM])
print("listening", flush=True)
if os.name == "nt":
    kernel.WaitForSingleObject(event, 60000)
else:
    signal.sigtimedwait([signal.SIGTERM], 60)
time.sleep(float(sys.argv[2]))
pathlib.Path(__file__).with_name("goodbye").touch()
"""


class Playing(unittest.TestCase):
    def play(self, name: str, port=None):
        """Play HOST in the folder `name`. Return the folder, what vkm returned or raised, and what it printed."""
        root = _vkm.scratch(name)
        host = root / "host.py"
        host.write_text(HOST, encoding="utf-8")
        tree = types.SimpleNamespace(host=lambda role: sys.executable)
        said = io.StringIO()
        with mock.patch.object(play, "development", lambda: tree), contextlib.redirect_stderr(said):
            try:
                ended = play.play_together(types.SimpleNamespace(name="game", root=host), 1, port)
            except SystemExit as stop:
                ended = stop
        return root, ended, said.getvalue()

    def test_a_player_starts_once_the_server_says_that_it_serves_and_not_before(self):
        _, ended, said = self.play("plays")
        self.assertEqual(ended, 0, said)
        self.assertIn("booting\nServing 'game'", said)

        # Given a port, HOST ends before it serves.
        root, ended, said = self.play("refused", port=27015)
        self.assertIsInstance(ended, SystemExit)
        self.assertIn("booting\nvkm: the server exited before any player started (code 7)", said)
        self.assertFalse((root / "came").exists())

    def test_an_agent_hears_of_the_tools_through_vkm_with_no_editor_open(self):
        root = _vkm.scratch("agent")
        asked = root / "asked"
        lines = [{"jsonrpc": "2.0", "id": n, "method": method} for n, method in enumerate(("initialize", "tools/list"))]
        asked.write_text("".join(json.dumps(line) + "\n" for line in lines), encoding="utf-8")
        tree = types.SimpleNamespace(host=lambda role: _vkm.BUILD / PRIMARY_PROGRAMS.name / f"vkm_{role}{shell.EXE}")
        with asked.open() as given, (root / "said").open("w") as said, \
                mock.patch.object(play, "development", lambda: tree), \
                mock.patch.object(play, "describe", lambda where: types.SimpleNamespace(root=where)), \
                mock.patch.object(sys, "stdin", given), mock.patch.object(sys, "stdout", said):
            self.assertEqual(play.cmd_mcp(types.SimpleNamespace(project=root)), 0)
        # Nothing but the answers, one to a line.
        shaken, listed = map(json.loads, (root / "said").read_text(encoding="utf-8").splitlines())
        self.assertIn("instructions", shaken["result"])
        self.assertIn("find", [tool["name"] for tool in listed["result"]["tools"]])


class Stopping(unittest.TestCase):
    def listening(self, name: str, goodbye: float):
        """Start LISTENING in the folder `name`. Return it once it listens, and the file that it makes at the end of its goodbye, which takes `goodbye` seconds."""
        source = _vkm.scratch(name) / "program.py"
        source.write_text(LISTENING, encoding="utf-8")
        program = subprocess.Popen(
            [sys.executable, str(source), shell.STOP_EVENT, str(goodbye)],
            stdout=subprocess.PIPE,
            encoding="utf-8"
        )
        self.addCleanup(program.stdout.close)
        self.assertEqual(program.stdout.readline(), "listening\n")
        return program, source.with_name("goodbye")

    @unittest.skipIf(os.name == "nt", "Windows has no SIGTERM between processes")
    def test_a_server_has_the_time_to_say_goodbye_when_vkm_is_told_to_stop(self):
        root = _vkm.scratch("stopped")
        host = root / "host.py"
        host.write_text(STOPPED, encoding="utf-8")
        # As vkm's main() hears it.
        self.addCleanup(signal.signal, signal.SIGTERM, signal.signal(signal.SIGTERM, lambda *_: sys.exit(143)))
        with self.assertRaises(SystemExit):
            shell.run([sys.executable, host])
        self.assertTrue((root / "goodbye").exists())

    def test_a_program_is_stopped_as_soon_as_ctrl_c_is_pressed(self):
        ended = _vkm.scratch("interrupted") / "ended"
        threading.Timer(0.5, _thread.interrupt_main).start()
        with self.assertRaises(KeyboardInterrupt):
            shell.run([sys.executable, "-c", "import pathlib, sys, time; time.sleep(4); pathlib.Path(sys.argv[1]).touch()", ended])
        self.assertFalse(ended.exists())

    def test_a_program_that_listens_for_a_stop_is_waited_for_and_any_other_is_ended(self):
        for name, goodbye, timeout, leaves in (("asked", 0.5, shell.STOP_TIMEOUT, True), ("deaf", 60, 0.1, False)):
            with self.subTest(name), mock.patch.object(shell, "STOP_TIMEOUT", timeout):
                program, said = self.listening(name, goodbye)
                shell.stop(program)
                self.assertEqual(program.returncode == 0, leaves, program.returncode)
                self.assertEqual(said.exists(), leaves)

        # Without a limit, one that is only waited for ends by itself, with 0.
        program = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(10)"])
        with mock.patch.object(shell, "STOP_TIMEOUT", None):
            shell.stop(program)
        self.assertNotEqual(program.returncode, 0)

if __name__ == "__main__":
    _vkm.main()
