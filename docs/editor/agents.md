# AI agents


An agent writes your game's code with its own hands, as it does in any project. By itself it does not see your scene, cannot place a thing in it, and cannot try what it wrote. The editor gives it a few more tools for that, through the Model Context Protocol (MCP), which most agents speak. The engine holds no key and calls no server: you use the agent that you have.


1. Open your project in the editor, and turn on **Preferences > AI Agents > Let Agents In**. It is off until you do, and it stays on for your other projects.
2. Press **Copy** on the same page, and save the text in the project's folder as the file that your agent reads. Codex and OpenCode read another form, so there you type a command in a terminal in that folder.
3. Start your agent in the project's folder, or open that folder in it, and agree when it asks whether you trust the folder or the server. Then ask it for something, such as "which lamps are in the scene?" or "put a row of five lamps along the pier".

| Agent, and its own page on this | What it takes |
|---|---|
| [Claude Code](https://code.claude.com/docs/en/mcp) | The text, as `.mcp.json`. When you start it with **Open Claude Code**, it needs none. |
| [Copilot CLI](https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-mcp-servers) | The text, as `.mcp.json` |
| [VS Code](https://code.visualstudio.com/docs/agent-customization/mcp-servers) | The text, as `.mcp.json` |
| [Cursor](https://cursor.com/docs/mcp) | The text, as `.cursor/mcp.json` |
| [Gemini CLI](https://geminicli.com/docs/tools/mcp-server/) | The text, as `.gemini/settings.json` |
| [Codex](https://developers.openai.com/codex/mcp) | `codex mcp add vkm -- vkm mcp "$PWD"` |
| [OpenCode](https://opencode.ai/docs/mcp-servers/) | `opencode mcp add vkm -- vkm mcp "$PWD"` |

- **When the file is there already,** add the `vkm` entry of the text to its `mcpServers`.
- **Keep the file out of your repository,** as it names folders of this computer.
- **In the Command Prompt of Windows,** write `"%CD%"` in place of `"$PWD"`. Where the terminal finds no `vkm`, write the path that the text has as `command`.
- **Codex keeps one list for all projects,** so type its command again when you go to another one.
- **Any other agent that speaks MCP** takes the `command` and the `args` of the text, where its own pages say.

The bar at the bottom of the editor names an agent once it has called a tool. A click on the name opens a list with **Send Away**, which hangs up on all of them and turns the preference off.

The agent may start before the editor does. Until then it can read the manual, and any other call tells it what you have to do first.

## What it can do

| Tool | What it gives |
|---|---|
| `project` | The folders of the project and the engine, the scenes and the open one, what you have selected, the behaviors, whether the game plays, the last errors |
| `manual` | A page of this manual, one section of a page, or what a search finds in it |
| `find` | The entities, by name, component, place or parent, each with its number, which is its `id` in the scene's file |
| `read` | The values of some entities, as the scene's file has them |
| `edit` | Makes, copies, moves, changes and deletes entities, and places prefabs and meshes: a list of changes, all of them or none |
| `settings` | Reads and changes the scene's environment and physics, and the project's settings |
| `undo` | Takes back the newest steps of the history that are an agent's |
| `scene` | Saves the open scene, opens another or begins a new one |
| `build` | Compiles the game's code and loads it into the editor, or gives the compiler's errors |
| `play` | Plays the game for some seconds with keys and a mouse of the agent's own, and pauses it: where the view is, what stands on the screen, and what went wrong |
| `look` | A picture of the view, of an entity, or from any place in the world |
| `assets` | The meshes, materials, sounds, prefabs and the rest that the project has, by the names a scene uses |
| `log` | What the editor and the game wrote to the log since the agent last asked |

`project`, `manual`, `find`, `read`, `look`, `assets` and `log` change nothing, and the agent is told so.

While the game plays, `find`, `read` and `edit` work on the running world, and what they change there lasts until the game opens the scene again, or is stopped.

`look` takes its picture once all in it is loaded and, unless the game runs, the light and the clouds have settled. It waits a few seconds for that at most, and its answer says when something was still loading.

The agent writes files itself, such as a prefab or a material, and calls a tool a moment later. So `edit`, `play`, `look` and `assets` look at the project's files first, and use them as they are now. While the game plays, no file is read again until it is stopped.

The game stands still between two calls of `play`, so the agent has all the time it needs to look and to think. It plays as slowly as it thinks: it can find out whether a door opens or a level can be finished, and not whether a fight is fun.

## What you can rely on

- **While it is off, nothing listens.**
- **Only programs that run as you, on this computer, get in.** The editor listens on the computer's own address, which the network does not reach, and a caller has to say a secret word. The word is new each time and stands in a file that only you can read.
- **An agent reaches the open project alone,** and the engine's manual.
- **You see each change as it is made, and one Undo takes back all of one call.** The step has the name that the agent gave it, such as "Lamps along the pier", and the bar at the bottom says it until you change something yourself.
- **Your selection and your windows stay as they are.** A build that an agent asked for does not bring up the Console. What goes wrong in its work is told to the agent, and to you in a message that goes by itself.
- **You go first.** While you drag something or are in the middle of changing a value, a change of an agent is refused and it tries again. While you play the game yourself, it neither plays, stops nor builds it, though `edit` works on the running world. A game that you paused is open to it. When it plays on, the view is the game's again. Its `undo` stops at a step of yours. It cannot leave a scene with changes that are not saved or while the game plays, nor write over another scene.
- **Your keys and your mouse stay yours while an agent plays.** It has its own, and the game hears nothing of yours for that time. You can pause or stop its game as if it were yours. The game stands still when the agent goes away in the middle of it.
- **Your view comes back.** For a picture of another place the view goes there for a few frames. The picture shows no grid, no markers and none of the debug views that you have on.
- **The calls run one after another,** at the start of a frame, and none while a world is opening.
- **An answer is 32 KB of text at most.** It says what it left out, so the agent asks for less at once. A picture is 1024 pixels wide at most.
- **A call takes less than a minute,** because many agents wait no longer. A build that needs more goes on, and the agent asks for it again. A world that needs more to open is the one thing that keeps it waiting.

## How it works

The agent starts `vkm mcp`, which starts the editor's program with `--agent`. That one opens no window. Its `McpServer` speaks the protocol over the program's input and output, and knows the tools and the manual, because it is the same program. For any other call, an `AgentCaller` connects to the editor that has the project open, and waits for the answer.

In the editor, `AgentDoor` listens while the preference is on. It leaves a file with the port and two secret words in `agents/`, beside the editor's settings, by which the callers find it. A caller says the one, and the door answers with the other: after a crash the file stays, and another program can have the port. `EditorSystem` updates it once a frame, and it runs each call there (`runAgentTool`), so a tool works on the world as a menu does and needs no lock. An agent names an entity by its number, which holds for one scene. So the door remembers which scene was open at the agent's last answer. When it is another one now, it says so and lets the call only look.

`play` gives the game an input of its own (`HostChrome::hands`), which the engine reads in place of the window's. `look` asks the engine for a screenshot, and makes it smaller on a worker before it is sent. `build` posts what the menu's Build posts, with `VkmRun::quiet`, so its output stands in the Console without bringing it up.

`McpServer` answers version 2026-07-28 of the protocol, which has no handshake, and the four versions before it, which begin with one. The code is in `src/editor/agent/`, in the editor's core.

## Add a tool

A tool is a row in `agentTools()`, with its name, what it says of itself, and a function. One that needs several frames returns an answer with `later` set, which the door calls once a frame until the work is done. One that changes nothing says so (`AgentTool::reads`), and so does one that uses what lies under `assets/` (`AgentTool::files`), for which the door has the project's files looked at first. The function takes a reflected struct, and the tips of its fields tell the agent what each argument is for, as they tell a person in the Inspector. An optional field may be left out. A function that takes that struct alone, as `manual`, needs no editor (`AgentTool::alone`).

- **A tool does a whole task,** such as "find entities by what they are", and not one step of it. Agents choose badly among many tools, and each one costs them room from the first word on. There are 15 at most, and a test keeps their list under 16 KB.
- **It answers in plain text with what the next step needs,** such as the number of each entity.
- **It refuses with an `AgentRefusal` that says what to do instead:** "no component is called 'Lihgt'. The components are: ...". The agent reads it and tries again.
