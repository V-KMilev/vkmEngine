"""How vkm fetches a pinned tool, tested against a server on this machine, and how the engine's configure finds one."""

import hashlib
import http.server
import io
import os
import select
import shutil
import socket
import subprocess
import tarfile
import threading
import unittest
from pathlib import Path
from unittest import mock

import _vkm

os.environ["VKM_TOOLS_DIR"] = str(_vkm.scratch("pinned_tools"))

from vkmcli import toolchain  # noqa: E402 - imported after the tools' folder is set
from vkmcli.shell import EXE  # noqa: E402

toolchain.DOWNLOAD_WAIT = 0.01


def archive() -> bytes:
    """Return a tool's archive, which holds one file in its bin/."""
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w:gz") as tar:
        data = b"#!/bin/sh\n"
        info = tarfile.TarInfo("fake-1/bin/fake")
        info.size = len(data)
        tar.addfile(info, io.BytesIO(data))
    return out.getvalue()


BLOB = archive()


class Server:
    """A server that answers the first `fails` requests with `status` and then serves BLOB. With a status of 0, it holds the request until the client lets go of it."""

    def __init__(self, fails: int, status: int):
        self.seen = 0
        self.abandoned = 0
        self.done = threading.Event()
        owner = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                owner.seen += 1
                if owner.seen <= fails:
                    if status == 0:
                        owner.hold(self.connection)
                        return
                    self.send_response(status)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Length", str(len(BLOB)))
                self.end_headers()
                self.wfile.write(BLOB)

            def log_message(self, *args):
                pass

        # Each request has its own thread, so one that is held does not hold up the next.
        self.http = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.http.daemon_threads = True
        threading.Thread(target=self.http.serve_forever, daemon=True).start()

    def hold(self, connection):
        while not self.done.is_set():
            ready, _, _ = select.select([connection], [], [], 0.05)
            if ready and not connection.recv(1, socket.MSG_PEEK):
                self.abandoned += 1
                return

    def url(self) -> str:
        return f"http://127.0.0.1:{self.http.server_port}/fake.tar.gz"

    def close(self):
        self.done.set()
        self.http.shutdown()


def fetch(test: unittest.TestCase, name: str, fails: int, status: int, sha256: str = ""):
    """Fetch the tool `name` from a Server(fails, status), and return the tool and the server."""
    server = Server(fails, status)
    test.addCleanup(server.close)
    pin = {"version": "1", "url": server.url(), "sha256": sha256 or hashlib.sha256(BLOB).hexdigest(), "bin": "bin"}
    tool = toolchain.Tool(name, pin)
    # On a thread with a deadline, so a fetch that hangs fails the test instead of never ending.
    worker = threading.Thread(target=lambda: _quietly(tool.fetch), daemon=True)
    worker.start()
    worker.join(60)
    test.assertFalse(worker.is_alive(), "the fetch hung")
    return tool, server


def _quietly(fn):
    try:
        fn()
    except SystemExit:
        pass


class PinnedTools(unittest.TestCase):
    def test_an_archive_that_fails_its_hash_is_refused_and_nothing_of_it_is_kept(self):
        tool, server = fetch(self, "forged", 0, 200, sha256="0" * 64)
        self.assertEqual(server.seen, 1)
        self.assertFalse(tool.present())
        self.assertFalse(tool.dir.exists())
        self.assertEqual([p.name for p in toolchain.tools_cache().iterdir() if "forged" in p.name or p.name.startswith("tmp")], [])

    def test_a_refusal_is_not_tried_again(self):
        tool, server = fetch(self, "missing", 1, 404)
        self.assertEqual(server.seen, 1)
        self.assertFalse(tool.present())

    def test_a_server_that_fails_is_tried_again_until_it_answers(self):
        tool, server = fetch(self, "flaky", toolchain.DOWNLOAD_ATTEMPTS - 1, 500)
        self.assertEqual(server.seen, toolchain.DOWNLOAD_ATTEMPTS)
        self.assertTrue(tool.present())
        self.assertTrue((tool.bin / "fake").is_file())

    def test_a_server_that_keeps_failing_is_given_up_on_after_the_attempts(self):
        tool, server = fetch(self, "down", toolchain.DOWNLOAD_ATTEMPTS, 503)
        self.assertEqual(server.seen, toolchain.DOWNLOAD_ATTEMPTS)
        self.assertFalse(tool.present())

    def test_a_server_that_says_nothing_is_let_go_and_tried_again(self):
        # Silence is waited out for the timeout: a short one, in this test alone, so no other fetch is cut by it.
        self.addCleanup(setattr, toolchain, "DOWNLOAD_TIMEOUT", toolchain.DOWNLOAD_TIMEOUT)
        toolchain.DOWNLOAD_TIMEOUT = 0.2
        tool, server = fetch(self, "silent", toolchain.DOWNLOAD_ATTEMPTS - 1, 0)
        self.assertEqual(server.seen, toolchain.DOWNLOAD_ATTEMPTS)
        self.assertEqual(server.abandoned, toolchain.DOWNLOAD_ATTEMPTS - 1)
        self.assertTrue(tool.present())

    @unittest.skipUnless(shutil.which("cmake"), "no cmake on PATH")
    def test_the_engines_configure_finds_the_pinned_compiler_in_a_folder_of_any_name(self):
        # The tools lie in the user's own folder. Its name can be Cyrillic, which a Windows code page such as 1252 does not hold.
        where = _vkm.scratch("\u041a\u0443\u0442\u0438\u044f")
        with mock.patch.dict(os.environ, VKM_TOOLS_DIR=str(where)):
            gcc = toolchain.pinned_tools(("gcc",))[0]
            gcc.dir.mkdir()
            gcc.marker.write_text(gcc.sha256, encoding="utf-8")
            asks = 'include("${FILE}")\nfile(WRITE "${CMAKE_CURRENT_LIST_DIR}/found" "${CMAKE_CXX_COMPILER}")\n'
            (where / "asks.cmake").write_text(asks, encoding="utf-8")
            file = _vkm.ENGINE / "cmake" / "pinned_toolchain.cmake"
            subprocess.run(["cmake", f"-DFILE={file.as_posix()}", "-DVKM_COMPILER=gcc", "-P", where / "asks.cmake"], check=True)
        self.assertEqual(Path((where / "found").read_text(encoding="utf-8")), gcc.bin / f"g++{EXE}")


if __name__ == "__main__":
    _vkm.main()
