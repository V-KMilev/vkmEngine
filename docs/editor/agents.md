# AI agents




1. Open your project in the editor, and turn on **Preferences > AI Agents > Let Agents In**. It is off until you do, and it stays on for your other projects.

The bar at the bottom of the editor names an agent once it has called a tool. A click on the name opens a list with **Send Away**, which hangs up on all of them and turns the preference off.

The agent may start before the editor does. Until then it can read the manual, and any other call tells it what you have to do first.

## What it can do

| Tool | What it gives |
|---|---|
| `manual` | A page of this manual, one section of a page, or what a search finds in it |
| `find` | The entities, by name, component, place or parent, each with its number, which is its `id` in the scene's file |
| `read` | The values of some entities, as the scene's file has them |
| `assets` | The meshes, materials, sounds, prefabs and the rest that the project has, by the names a scene uses |
| `log` | What the editor and the game wrote to the log since the agent last asked |


## What you can rely on

- **While it is off, nothing listens.**
- **Only programs that run as you, on this computer, get in.** The editor listens on the computer's own address, which the network does not reach, and a caller has to say a secret word. The word is new each time and stands in a file that only you can read.
- **An agent reaches the open project alone,** and the engine's manual.

## How it works

The agent starts `vkm mcp`, which starts the editor's program with `--agent`. That one opens no window. Its `McpServer` speaks the protocol over the program's input and output, and knows the tools and the manual, because it is the same program. For any other call, an `AgentCaller` connects to the editor that has the project open, and waits for the answer.

In the editor, `AgentDoor` listens while the preference is on. It leaves a file with the port and two secret words in `agents/`, beside the editor's settings, by which the callers find it. A caller says the one, and the door answers with the other: after a crash the file stays, and another program can have the port. `EditorSystem` updates it once a frame, and it runs each call there (`runAgentTool`), so a tool works on the world as a menu does and needs no lock. An agent names an entity by its number, which holds for one scene. So the door remembers which scene was open at the agent's last answer. When it is another one now, it says so and lets the call only look.

`McpServer` answers version 2026-07-28 of the protocol, which has no handshake, and the four versions before it, which begin with one. The code is in `src/editor/agent/`, in the editor's core.

## Add a tool


- **A tool does a whole task,** such as "find entities by what they are", and not one step of it. Agents choose badly among many tools, and each one costs them room from the first word on. There are 15 at most, and a test keeps their list under 16 KB.
- **It answers in plain text with what the next step needs,** such as the number of each entity.
