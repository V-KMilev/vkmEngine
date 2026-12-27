# AI agents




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
| `manual` | A page of this manual, one section of a page, or what a search finds in it |
| `find` | The entities, by name, component, place or parent, each with its number, which is its `id` in the scene's file |
| `read` | The values of some entities, as the scene's file has them |
| `edit` | Makes, copies, moves, changes and deletes entities, and places prefabs and meshes: a list of changes, all of them or none |
| `settings` | Reads and changes the scene's environment and physics, and the project's settings |
| `undo` | Takes back the newest steps of the history that are an agent's |
| `scene` | Saves the open scene, opens another or begins a new one |
| `assets` | The meshes, materials, sounds, prefabs and the rest that the project has, by the names a scene uses |
| `log` | What the editor and the game wrote to the log since the agent last asked |


## What you can rely on

- **While it is off, nothing listens.**
- **Only programs that run as you, on this computer, get in.** The editor listens on the computer's own address, which the network does not reach, and a caller has to say a secret word. The word is new each time and stands in a file that only you can read.
- **An agent reaches the open project alone,** and the engine's manual.
- **You see each change as it is made, and one Undo takes back all of one call.** The step has the name that the agent gave it, such as "Lamps along the pier", and the bar at the bottom says it until you change something yourself.
- **Your selection and your windows stay as they are.** A build that an agent asked for does not bring up the Console. What goes wrong in its work is told to the agent, and to you in a message that goes by itself.
- **The calls run one after another,** at the start of a frame, and none while a world is opening.

## How it works

The agent starts `vkm mcp`, which starts the editor's program with `--agent`. That one opens no window. Its `McpServer` speaks the protocol over the program's input and output, and knows the tools and the manual, because it is the same program. For any other call, an `AgentCaller` connects to the editor that has the project open, and waits for the answer.

In the editor, `AgentDoor` listens while the preference is on. It leaves a file with the port and two secret words in `agents/`, beside the editor's settings, by which the callers find it. A caller says the one, and the door answers with the other: after a crash the file stays, and another program can have the port. `EditorSystem` updates it once a frame, and it runs each call there (`runAgentTool`), so a tool works on the world as a menu does and needs no lock. An agent names an entity by its number, which holds for one scene. So the door remembers which scene was open at the agent's last answer. When it is another one now, it says so and lets the call only look.

`McpServer` answers version 2026-07-28 of the protocol, which has no handshake, and the four versions before it, which begin with one. The code is in `src/editor/agent/`, in the editor's core.

## Add a tool


- **A tool does a whole task,** such as "find entities by what they are", and not one step of it. Agents choose badly among many tools, and each one costs them room from the first word on. There are 15 at most, and a test keeps their list under 16 KB.
- **It answers in plain text with what the next step needs,** such as the number of each entity.
- **It refuses with an `AgentRefusal` that says what to do instead:** "no component is called 'Lihgt'. The components are: ...". The agent reads it and tries again.
