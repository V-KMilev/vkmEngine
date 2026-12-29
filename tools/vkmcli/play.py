"""Run a project alone, in the editor, as a server, or with several players."""

from __future__ import annotations

import subprocess
import sys
import threading
import time

from . import shell
from .build import build_module, up_to_date
from .engine import development
from .project import Project, describe
from .shell import die, note, run, say, show, stop

# What a server says once it takes players (app/server/main.cpp).
SERVING = "Serving '"

# Makes the editor's program the server that an AI agent talks to (AGENT_FLAG, app/editor/main.cpp).
AGENT = "--agent"


def cmd_edit(args) -> int:
    """Build a project and open it in the editor, even when the build fails."""
    project = describe(args.project)
    if build_module(project, development(), jobs=args.jobs):
        say("the build failed; opening the editor on the module built last")
    return run([development().host("editor"), project.root])


def cmd_mcp(args) -> int:
    """Serve the AI agent that started this, which talks over the input and the output (docs/editor/agents.md)."""
    project = describe(args.project)
    # Named, because on Windows a program does not get a pipe otherwise.
    return run([development().host("editor"), project.root, AGENT], stdin=sys.stdin, stdout=sys.stdout)


def cmd_run(args) -> int:
    if args.connect and args.players:
        die("--connect joins a game served elsewhere and --players serves one here; name one of them")
    if args.port and not args.players:
        die("--port is where --players serves; with --connect, give it as HOST:PORT")

    project = describe(args.project)
    if rc := up_to_date(project, args.jobs):
        return rc
    if args.players:
        return play_together(project, args.players, args.port)
    joins = ["--connect", args.connect] if args.connect else []
    return run([development().host("runtime"), project.root, *joins])


def cmd_serve(args) -> int:
    project = describe(args.project)
    if rc := up_to_date(project, args.jobs):
        return rc
    return run([development().host("server"), project.root, *(["--port", str(args.port)] if args.port else [])])


def passed_on(program: subprocess.Popen):
    """Pass on what a program says, and give it line by line."""
    for line in program.stdout:
        note(line, end="")
        yield line
    program.stdout.close()


def play_together(project: Project, players: int, port: int | None) -> int:
    """Serve a project and start `players` clients on it, from one terminal."""
    engine = development()
    server_exe = engine.host("server")
    client_exe = engine.host("runtime")
    d = project.root

    address = f"127.0.0.1:{port}" if port else "127.0.0.1"
    serve_args = ["--port", str(port)] if port else []

    say(f"serving {project.name} and starting {players} player(s) against it; close any window to end it")
    children = []
    try:
        if shell.VERBOSE:
            show([server_exe, d, *serve_args])
        server = subprocess.Popen(
            [str(server_exe), str(d), *serve_args],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            encoding="utf-8",
            errors="replace"
        )
        children.append(server)
        if not any(SERVING in line for line in passed_on(server)):
            die(f"the server exited before any player started (code {server.wait()})")
        threading.Thread(target=list, args=[passed_on(server)]).start()

        for _ in range(players):
            # Fullscreen, one player would hide the other.
            client = [client_exe, d, "--connect", address, "--windowed"]
            if shell.VERBOSE:
                show(client)
            # Each client takes a log file of its own.
            children.append(subprocess.Popen([str(c) for c in client]))

        # End when any of them ends.
        while True:
            for child in children:
                if child.poll() is not None:
                    return child.returncode
            time.sleep(shell.LOOK_EVERY)
    except KeyboardInterrupt:
        return 0
    finally:
        # The clients first, so the server does not wait for them to time out.
        stop(*reversed(children))
