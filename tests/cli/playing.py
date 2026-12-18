"""How `vkm run --players` starts a server and its players."""

import contextlib
import io
import sys
import types
import unittest
from unittest import mock

import _vkm

from vkmcli import play  # noqa: E402 - _vkm put tools/ on the path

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

    def test_a_player_starts_once_the_server_says_it_serves_and_its_lines_are_passed_on(self):
        _, ended, said = self.play("plays")
        self.assertEqual(ended, 0, said)
        self.assertIn("booting\nServing 'game'", said)

    def test_no_player_starts_on_a_server_that_ends_before_it_serves(self):
        root, ended, said = self.play("refused", port=27015)
        self.assertIsInstance(ended, SystemExit)
        self.assertIn("booting\nvkm: the server exited before any player started (code 7)", said)
        self.assertFalse((root / "came").exists())


if __name__ == "__main__":
    _vkm.main()
