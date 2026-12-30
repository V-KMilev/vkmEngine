"""An agent of the Agent Client Protocol that is no AI, for the tests of the editor's chat.

It reads a line of JSON-RPC at a time, and does what the person's words say: "ask" waits to be allowed, "work" tells a plan and is at it until it is stopped, "leave" ends the program, and anything else is said back in two pieces.
"""

import json
import sys


def write(message):
    print(json.dumps({"jsonrpc": "2.0", **message}), flush=True)


def news(update):
    write({"method": "session/update", "params": {"sessionId": "one", "update": update}})


def say(text):
    news({"sessionUpdate": "agent_message_chunk", "messageId": "m", "content": {"type": "text", "text": text}})


def ask(number):
    # Agents call a command by all of its words, and give them once more beside what it is for.
    command = "paint " + "the wall and " * 1000 + "the door"
    call = {"toolCallId": f"paint {number}", "title": command, "status": "pending",
            "rawInput": {"command": command, "description": "The room gets its color"}}
    options = [
        {"optionId": "yes", "name": "Allow", "kind": "allow_once"},
        {"optionId": "no", "name": "Refuse", "kind": "reject_once"},
    ]
    write({"id": number, "method": "session/request_permission",
           "params": {"sessionId": "one", "toolCall": call, "options": options}})


def plan():
    steps = {"Mix the color": "completed", "Paint the wall": "in_progress", "Open the window": "pending"}
    news({"sessionUpdate": "plan", "entries": [
        {"content": content, "priority": "medium", "status": status} for content, status in steps.items()]})


def main():
    prompt = None
    asked = 100  # the number of its own last request
    for line in sys.stdin:
        message = json.loads(line)
        method = message.get("method")
        if method == "initialize":
            write({"id": message["id"], "result": {"protocolVersion": 1, "agentInfo": {"name": "parrot", "title": "Parrot"}}})
        elif method == "session/new":
            write({"id": message["id"], "result": {"sessionId": "one"}})
        elif method == "session/prompt":
            prompt = message["id"]
            words = message["params"]["prompt"][0]["text"]
            if words == "leave":
                sys.exit("The parrot has flown.")
            if words == "ask":
                asked += 1
                ask(asked)
                continue
            if words == "work":
                plan()
                continue
            say("You said ")
            say(words)
            write({"id": prompt, "result": {"stopReason": "end_turn"}})
        elif method == "session/cancel":
            write({"id": prompt, "result": {"stopReason": "cancelled"}})
        elif message.get("id") == asked:
            allowed = message["result"]["outcome"].get("optionId") == "yes"
            news({"sessionUpdate": "tool_call_update", "toolCallId": f"paint {asked}", "status": "completed" if allowed else "failed"})
            write({"id": prompt, "result": {"stopReason": "end_turn"}})


main()
