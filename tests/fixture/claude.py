"""A Claude Code that is no AI, for the tests of the editor's chat.

It asks in its terminal whether the folder is trusted, and tells by the hooks of its settings what happens. It takes words as the chat types them, and does what they say: "ask" waits to be allowed, "choose" asks for a color, "choose some" for several and "choose two" for one after the other, "stay" says something and goes on until it is stopped, "leave" ends the program, "variables" tells those that are meant for it, "/menu" opens one, of which no hook tells, "/config" one that goes with Enter, "/model" and a name picks that model, and anything else is said back in two pieces.
"""

import itertools
import json
import os
import subprocess
import sys
import termios
import tty

MESSAGES = itertools.count()
GIVEN = dict(zip(sys.argv[1::2], sys.argv[2::2]))
with open(GIVEN["--settings"]) as file:
    SETTINGS = json.load(file)


def tell(name, **event):
    hook = SETTINGS["hooks"][name][0]["hooks"][0]
    whole = {"hook_event_name": name, "session_id": "one", "cwd": os.getcwd(), **event}
    ran = subprocess.run([hook["command"], *hook["args"]], input=json.dumps(whole), stdout=subprocess.PIPE, universal_newlines=True)
    return json.loads(ran.stdout or "{}")


def show(model):
    """What stands below the field, which a shell writes. The limit of the five hours has begun anew long ago."""
    status = {"session_id": "one", "model": {"id": f"claude-{model}-1", "display_name": model.title()},
              "context_window": {"used_percentage": 8}, "rate_limits": {"seven_day": {"used_percentage": 44, "resets_at": 4102444800}, "five_hour": {"used_percentage": 99, "resets_at": 1}}}
    print(subprocess.run(SETTINGS["statusLine"]["command"], shell=True, input=json.dumps(status), stdout=subprocess.PIPE, universal_newlines=True).stdout, end="\r\n", flush=True)


def say(*pieces):
    message = str(next(MESSAGES))
    for piece in pieces:
        tell("MessageDisplay", message_id=message, delta=piece)


def ask():
    call = {"tool_name": "Bash", "tool_input": {"command": "touch a.txt"}}
    tell("PreToolUse", tool_use_id="touch", **call)
    answer = tell("PermissionRequest", **call)
    if answer.get("hookSpecificOutput", {}).get("decision") == {"behavior": "allow"}:
        tell("PostToolUse", tool_use_id="touch", tool_response={"stdout": "made"}, **call)


def choose(how):
    colors = [{"label": "Red", "description": "As the roof"}, {"label": "Blue", "description": "As the sea"}]
    asked = ["Which color?", "Which for the door?"][:2 if how == "two" else 1]
    call = {"tool_name": "AskUserQuestion", "tool_input": {"questions": [{"question": words, "multiSelect": how == "some", "options": colors} for words in asked]}}
    tell("PreToolUse", tool_use_id="color", **call)
    answers = tell("PermissionRequest", **call)["hookSpecificOutput"]["decision"]["updatedInput"]["answers"]
    say("You want " + " and ".join(answers[words] for words in asked))


def variables():
    say(" ".join(sorted(name + "=" + value for name, value in os.environ.items() if name.startswith("CLAUDE"))))


def keys():
    """The keys one after another, a paste as one."""
    held = b""
    while True:
        held += os.read(0, 4096)
        while held:
            size = 1
            if held.startswith(b"\x1b[200~"):
                end = held.find(b"\x1b[201~")
                if end < 0:
                    break
                size = end + 6
            elif held.startswith(b"\x18"):
                size = 2
                if len(held) < size:
                    break
            yield held[:size]
            held = held[size:]


def main():
    tty.setraw(0)
    pressed = keys()
    print("Do you trust the files in this folder?", end="\r\n", flush=True)
    while next(pressed) != b"\r":
        pass
    tell("SessionStart", source="startup")
    show("opus")
    field = ""
    works = False
    for key in pressed:
        if key.startswith(b"\x1b[200~"):
            field += key[6:-6].decode()
        elif key == b"\x03" and works:
            works = False
            tell("Interrupt")
        elif key == b"\x18\x13" and field:
            words, field = field, ""
            if words == "/menu":
                continue
            if words == "/config":
                while next(pressed) != b"\r":
                    pass
                show("haiku")
                continue
            if words.startswith("/model "):
                show(words[7:])
                continue
            tell("UserPromptSubmit", prompt=words)
            if words == "leave":
                print("See you.", end="\r\n", flush=True)
                return
            if words == "stay":
                works = True
                say("It goes on")
                continue
            if words == "ask":
                ask()
            elif words.startswith("choose"):
                choose(words[7:])
            elif words == "variables":
                variables()
            else:
                say("You said ", words)
            tell("Stop")


before = termios.tcgetattr(0)
try:
    main()
finally:
    termios.tcsetattr(0, termios.TCSADRAIN, before)
