// The AI Chat: the program that an agent is, and the window in which a person talks with it.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "agent/agent_door.h"
#include "chat/chat.h"
#include "chat/chat_session.h"
#include "core/clock.h"
#include "editor_settings.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "panels/chat_panel.h"
#include "session/project/build_controller.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/links.h"

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/text.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace {

using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Stage = ChatSession::Stage;

// The AI Chat, as narrow and as low as it may get beside other windows.
struct Window {
    Bench           bench;
    Pointer         pointer;
    Chat            chat;
    AgentDoor       door{[this](const json& event) { return chat.hear(event); }};
    BuildController build;
    ChatPanel       panel;

    // With the agent that @p command starts picked.
    explicit Window(const std::string& command) {
        openProject();
        applyEditorTheme(1.0f);
        ImGui::GetIO().DisplaySize  = ImVec2(300.0f, 260.0f);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        bench.desk.state.project.open             = true;
        bench.desk.state.person.panels.showChat   = true;
        bench.desk.state.person.prefs.chatCommand = command;
        frame();
    }

    // What the editor does at the start of a frame.
    void begin() {
        bench.frame.clock.beginFrame();
        door.update(bench.desk.ec, build);
        chat.update(bench.desk.ec, door.port());
    }

    void frame() {
        begin();
        pointer.frame([this] { panel.draw(bench.desk.state, chat); });
    }

    // A box has its height a frame after what is in it, and what makes room for it another frame after that. A person has had the time to read what is new.
    void settle() {
        const float usual = std::exchange(ImGui::GetIO().DeltaTime, 0.2f);
        for (int i = 0; i < 4; ++i) frame();
        ImGui::GetIO().DeltaTime = usual;
    }

    // Draws a frame, and returns all words in it, also those that are scrolled out of sight.
    std::string words() {
        std::string shown;
        begin();
        pointer.frame([&] {
            ImGui::LogToBuffer();
            panel.draw(bench.desk.state, chat);
            shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return shown;
    }

    // These draw a frame, and say whether the agent has come so far.
    bool comesTo(Stage stage) {
        frame();
        return chat.session() && chat.session()->stage() == stage;
    }
    bool asks() {
        frame();
        return chat.session()->question() != nullptr;
    }
    bool elsewhere() {
        frame();
        return chat.session()->elsewhere();
    }
    bool says(const std::string& words) {
        frame();
        const auto& entries = chat.session()->entries();
        return !entries.empty() && entries.back().text == words;
    }

    // Whether that is the value of the agent's first choice.
    bool counts(const std::string& value) {
        frame();
        return chat.session()->choices().front().current == value;
    }

    void start() {
        press("Start", "Viewport");
        WAIT_FOR(comesTo(Stage::Ready));
    }

    // The outermost window of the last frame whose name has @p box.
    static ImGuiWindow* named(const std::string& box) {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (window->Active && std::string(window->Name).find(box) != std::string::npos) return window;
        }
        return nullptr;
    }

    // Press the button in named(@p box), after what @p within pushes to its id.
    void press(const char* button, const std::string& box, const char* within = nullptr) {
        settle();
        ImGuiWindow* found = named(box);
        REQUIRE(found);
        const ImGuiID seed = within ? found->GetID(within) : found->ID;
        ImGui::ActivateItemByID(ImHashStr(button, 0, seed));
        frame();
        frame();
    }

    void click(const glm::vec2& at) {
        pointer.moveTo(at);
        frame();
        pointer.button(true);
        frame();
        pointer.button(false);
        frame();
    }

    void type(const std::string& words) {
        frame();
        frame();
        ImGui::GetIO().AddInputCharactersUTF8(words.c_str());
        frame();
    }

    void enter(ImGuiKey with = ImGuiKey_None) {
        if (with != ImGuiKey_None) pointer.key(with, true);
        pointer.key(ImGuiKey_Enter, true);
        frame();
        pointer.key(ImGuiKey_Enter, false);
        if (with != ImGuiKey_None) pointer.key(with, false);
        frame();
    }

    // Whether no key of a person who goes on writing leads to a button, neither to one of the question's nor to those at the top.
    bool keepsItsQuestion() {
        for (const ImGuiKey way : {ImGuiKey_Home, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_PageUp, ImGuiKey_Tab}) {
            for (const ImGuiKey key : {way, way, ImGuiKey_Space, ImGuiKey_Enter}) {
                pointer.key(key, true);
                frame();
                pointer.key(key, false);
                frame();
                if (!chat.session() || !chat.session()->question() || !named("##question")) return false;
            }
        }
        return chat.session()->waiting().empty();
    }

    const ChatEntry& last() { return chat.session()->entries().back(); }
};

#if defined(VKM_TEST_PYTHON)

// A command that runs the one line of Python @p code.
std::string pythonCommand(const std::string& code) { return "\"" VKM_TEST_PYTHON "\" -c \"" + code + "\""; }

// The command of the agent of tests/fixture/agent.py.
std::string parrot() {
    return "\"" VKM_TEST_PYTHON "\" \"" + (Roots::engineRoot() / "tests" / "fixture" / "agent.py").string() + "\"";
}

#if !defined(_WIN32)

// Makes a program of a shell's line.
void makeProgram(const std::filesystem::path& file, const std::string& line) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file) << "#!/bin/sh\n" << line << "\n";
    std::filesystem::permissions(file, std::filesystem::perms::owner_all);
}

// A computer of its own, on which `claude` is tests/fixture/claude.py once it is moved from the folder returned into bin/, and never the person's own.
std::filesystem::path makeComputer() {
    const std::filesystem::path place = scratch() / "computer";
    makeProgram(place / "claude", "exec '" VKM_TEST_PYTHON "' '" + (Roots::engineRoot() / "tests" / "fixture" / "claude.py").string() + "' \"$@\"");
    std::filesystem::create_directories(place / "bin");
    // The tests may run in a terminal of Claude Code's.
    std::vector<std::string> inherited;
    for (char** variable = environ; *variable; ++variable) {
        const std::string name = std::string(*variable).substr(0, std::string(*variable).find('='));
        if (name.rfind("CLAUDE", 0) == 0) inherited.push_back(name);
    }
    for (const std::string& name : inherited) unsetenv(name.c_str());
    setenv("HOME", place.c_str(), 1);
    setenv("PATH", ((place / "bin").string() + ":/usr/bin:/bin").c_str(), 1);
    return place;
}

#endif

#endif

} // namespace

TEST("a command is its program and its arguments, one with a space in it in double quotes") {
    CHECK(wordsOf("npx -y  @a/b") == std::vector<std::string>{"npx", "-y", "@a/b"});
    CHECK(wordsOf("\"C:/My Tools/agent.exe\" --name \"\" x\"y z\"") == std::vector<std::string>{"C:/My Tools/agent.exe", "--name", "", "xy z"});
    CHECK(wordsOf("  ").empty());
}

TEST("an agent that cannot be started says why, and those that the chat offers are complete") {
    openProject();
    Bench bench;
    Chat chat;
    chat.start(bench.desk.state, "no_such_agent --acp");
    CHECK(!chat.session());
    CHECK(chat.refusal().find("no_such_agent") != std::string::npos);
    CHECK(bench.desk.state.person.prefs.chatCommand == "no_such_agent --acp");
    CHECK(!bench.desk.state.person.prefs.letAgentsIn);

    CHECK(!knownAgents().empty());
    for (const KnownAgent& agent : knownAgents()) {
        CHECK(!agent.name.empty());
        // The person gives the command of the last.
        CHECK(wordsOf(agent.command).empty() == (&agent == &knownAgents().back()));
        CHECK(!agent.note.empty());
        CHECK(agent.page.rfind("https://", 0) == 0);
        CHECK(!agent.pageSays.empty());
        CHECK(agent.setup.empty() == agent.setupSays.empty());
        // One that speaks the protocol offers its own.
        CHECK(agent.hooks != agent.choices.empty());
        for (const ChatChoice& choice : agent.choices) {
            CHECK(!choice.name.empty());
            CHECK(!choice.values.empty());
            for (const ChatChoice::Value& value : choice.values) {
                CHECK(!value.id.empty());
                CHECK(!value.name.empty());
            }
        }
    }
}

TEST("a program that is no agent shows its own words or how long it has said nothing, and one that never stops writing them is ended") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run a program with");
#else
    Window window(pythonCommand("import sys; sys.stdin.read()"));
    window.press("Start", "Viewport");
    ImGui::GetIO().DeltaTime = 61.0f;
    CHECK(countIn(window.words(), "Starting 1:01") == 1);

    const auto lastOf = [&window](const std::string& code) {
        EditorState& state = window.bench.desk.state;
        Chat chat;
        chat.start(state, pythonCommand(code));
        const auto ended = [&] {
            chat.update(window.bench.desk.ec, window.door.port());
            return chat.session() && chat.session()->stage() == Stage::Ended;
        };
        WAIT_FOR(ended());
        return chat.session()->entries().back().text;
    };
    CHECK(lastOf("print('usage: parrot FILE')").find("usage: parrot FILE") != std::string::npos);
    const std::string flood = lastOf("while True: print('still at it')");
    CHECK(flood.find("no messages of the protocol") != std::string::npos);
    CHECK(flood.size() < 4096);
#endif
}

TEST("a press installs Claude Code in the window, and then its own questions stand there and have the keyboard") {
#if !defined(VKM_TEST_PYTHON) || defined(_WIN32)
    skip("the stand-in for Claude Code needs Python and a terminal of Linux");
#else
    const std::filesystem::path place = makeComputer();
    // Fails the first time, as without a network. No line of the maker's runs.
    makeProgram(place / "bin" / "bash", "cd '" + place.string() + "'; mkdir tried || { mkdir -p .local/bin; mv claude .local/bin; exit 0; }; exit 1");
    Window window("claude");
    window.press("Install Claude Code", "Viewport");
    WAIT_FOR(countIn(window.words(), "It has ended, and its last words stand below.") == 1);
    CHECK(!window.chat.session());
    window.press("Install Claude Code", "##chat");
    const std::string asks = "waits for you here. The arrow keys choose";
    WAIT_FOR(countIn(window.words(), asks) == 1);
    CHECK(window.chat.session()->stage() == Stage::Connecting);
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(countIn(window.words(), asks) == 0);
    window.type("hello");
    window.enter();
    WAIT_FOR(window.says("You said hello"));
#endif
}

TEST("a talk with Claude Code goes through its terminal and its hooks, and nothing of it is left when it ends") {
#if !defined(VKM_TEST_PYTHON) || defined(_WIN32)
    skip("the stand-in for Claude Code needs Python and a terminal of Linux");
#else
    const std::filesystem::path place = makeComputer();
    std::filesystem::rename(place / "claude", place / "bin" / "claude");
    // As when the editor was started from within one.
    for (const char* name : {"CLAUDECODE", "CLAUDE_CODE_SSE_PORT", "CLAUDE_CODE_CHILD_SESSION", "CLAUDE_CODE_SESSION_ID"}) setenv(name, "1", 1);
    // It is the same agent with arguments of the person's own.
    Window window("claude --model haiku");
    window.press("Start", "Viewport");
    WAIT_FOR(window.elsewhere());
    // Its tools work in this editor, whichever others have the project open.
    json tools;
    REQUIRE(readJsonFile(EditorSettings::agentStarts() / (std::to_string(window.door.port()) + "-tools.json"), tools, "The tools"));
    CHECK(tools["mcpServers"]["vkm"]["args"] == json::array({"--agent", std::to_string(window.door.port())}));
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.door.names().empty());

    // Its status line reaches the window too, and a pick leaves the chat where it is.
    WAIT_FOR(countIn(window.words(), "memory 92%") == 1);
    CHECK(countIn(window.words(), "week 56%") == 1);
    CHECK(countIn(window.words(), "5 hours") == 0);
    REQUIRE(window.chat.session()->choices().size() == 1);
    CHECK(window.chat.session()->choices()[0].current == "opus");
    window.chat.session()->choose("model", "haiku");
    WAIT_FOR(window.counts("haiku"));
    CHECK(!window.elsewhere());
    CHECK(window.chat.session()->entries().empty());

    window.type("variables");
    window.enter();
    // It is said once Claude Code tells that it has it, and not before.
    CHECK(window.chat.session()->entries().empty());
    CHECK(window.chat.session()->waiting() == "variables");
    WAIT_FOR(window.says("CLAUDE_CODE_DISABLE_AGENT_VIEW=1 CLAUDE_CODE_DISABLE_ALTERNATE_SCREEN=1 CLAUDE_CODE_FORCE_STRIKETHROUGH=1"));
    CHECK(window.chat.session()->entries().front().text == "variables");

    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type("ask");
    window.enter();
    WAIT_FOR(window.asks());
    window.press("Allow", "##question", "allow");
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().state == State::Done);
    CHECK(window.last().detail == "made");

    // What was said after a command that opens a menu goes out once the menu has gone.
    window.chat.session()->say("/config");
    window.chat.session()->say("behind");
    WAIT_FOR(window.elsewhere());
    window.settle();
    CHECK(window.chat.session()->waiting() == "behind");
    CHECK(countIn(window.words(), "waits for you here") == 1);
    window.enter();
    WAIT_FOR(window.says("You said behind"));
    CHECK(!window.elsewhere());
    WAIT_FOR(window.comesTo(Stage::Ready));

    // The terminal does not come under the hands of a person who writes.
    window.type("/menu");
    window.enter();
    window.type("hello");
    WAIT_FOR(window.elsewhere());
    CHECK(countIn(window.words(), "may wait for you in its terminal") == 1);
    window.enter();
    WAIT_FOR(window.says("You said hello"));

    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type("stay");
    window.enter();
    WAIT_FOR(window.says("It goes on"));
    window.press("Stop", "##chat");
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().text == "Stopped.");

    window.type("stay");
    window.enter();
    WAIT_FOR(window.says("It goes on"));
    window.type("too late");
    window.enter();
    window.bench.desk.state.person.prefs.letAgentsIn = false;
    WAIT_FOR(window.comesTo(Stage::Ended));
    CHECK(std::filesystem::is_empty(EditorSettings::agentStarts()));

    window.press("Start Again", "##chat");
    WAIT_FOR(window.elsewhere());
    CHECK(countIn(window.words(), "waits for you here") == 1);
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ready));
    // What was not taken is in the field again.
    window.settle();
    window.enter();
    WAIT_FOR(window.says("You said too late"));

    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type("leave");
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ended));
    window.press("Close", "##chat");
    CHECK(!window.chat.session());
    CHECK(std::filesystem::is_empty(EditorSettings::agentStarts()));
#endif
}

TEST("words that were begun for the talk answer no question, are there again after it, and an answer has a field of its own") {
#if !defined(VKM_TEST_PYTHON) || defined(_WIN32)
    skip("the stand-in for Claude Code needs Python and a terminal of Linux");
#else
    const std::filesystem::path place = makeComputer();
    std::filesystem::rename(place / "claude", place / "bin" / "claude");
    Window window("claude");
    window.press("Start", "Viewport");
    WAIT_FOR(window.elsewhere());
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ready));

    window.type("next ");
    window.chat.session()->say("choose");
    WAIT_FOR(window.asks());
    window.type("step");
    CHECK(window.keepsItsQuestion());
    CHECK(countIn(window.words(), "As the roof") == 1);
    window.press("Blue", "##options", "Blue");
    WAIT_FOR(window.says("You want Blue"));
    WAIT_FOR(window.comesTo(Stage::Ready));
    window.settle();
    window.enter();
    WAIT_FOR(window.says("You said next step"));

    // With nothing begun, the answer has the keyboard.
    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type("choose two");
    window.enter();
    WAIT_FOR(window.asks());
    for (const char* color : {"Green", "Gold"}) {
        window.settle();
        window.type(color);
        window.enter();
    }
    WAIT_FOR(window.says("You want Green and Gold"));

    WAIT_FOR(window.comesTo(Stage::Ready));
    window.settle();
    window.type("choose some");
    window.enter();
    WAIT_FOR(window.asks());
    window.settle();
    window.type("Gold");
    for (const char* color : {"Red", "Blue", "Red"}) window.press(color, "##options");
    window.press("Answer", "##question");
    WAIT_FOR(window.says("You want Blue, Gold"));
#endif
}

TEST("the AI Chat starts an agent, passes on what is typed and picked, and says when the agent is gone") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    window.start();
    CHECK(window.bench.desk.state.person.prefs.letAgentsIn);
    CHECK(window.chat.session()->name() == "Parrot");

    window.type("hello");
    window.enter(ImGuiMod_Shift);
    window.type("you");
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().text == "You said hello\nyou");

    window.type("ask");
    window.enter();
    WAIT_FOR(window.asks());
    CHECK(window.bench.desk.sayings().empty());
    window.press("Allow", "##question", "yes");
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().state == State::Done);

    // Behind the Inspector, or not shown at all.
    EditorState& state = window.bench.desk.state;
    const auto told = [&window](const char* words) {
        window.frame();
        return window.bench.desk.said(words);
    };
    state.shell.behind.set(static_cast<size_t>(EditorWindow::Chat));
    window.chat.session()->say("ask");
    WAIT_FOR(told("waits for your answer"));
    state.shell.behind.reset();
    state.person.panels.showChat = false;
    window.chat.session()->answer("no");
    WAIT_FOR(told("is done"));
    CHECK(window.bench.desk.sayings().size() == 2);
    CHECK(window.last().state == State::Failed);

    window.type("leave");
    window.enter();
    WAIT_FOR(window.comesTo(Stage::Ended));
    CHECK(window.last().text.find("The parrot has flown.") != std::string::npos);
    CHECK(window.bench.desk.said("could not go on"));

    // Another agent, while the person types elsewhere. It ends with the project that it works in.
    window.press("Start Again", "##chat");
    ImGui::ClearActiveID();
    ImGui::FocusWindow(nullptr);
    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type("not for you");
    window.enter();
    CHECK(window.chat.session()->entries().empty());
    openProject("other");
    window.frame();
    CHECK(!window.chat.session());
#endif
}

TEST("a talk ends once no agent is let in, and the person goes on writing in the next one") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    // While a world opens nothing can start, and the window says so.
    window.bench.desk.ec.opening = true;
    window.press("Start", "Viewport");
    CHECK(!window.chat.session());
    CHECK(countIn(window.words(), "It starts once the scene is open.") == 1);
    window.bench.desk.ec.opening = false;
    WAIT_FOR(window.comesTo(Stage::Ready));

    window.type("hello");
    window.bench.desk.state.person.prefs.letAgentsIn = false;
    WAIT_FOR(window.comesTo(Stage::Ended));
    CHECK(window.last().text.find("Let Agents In") != std::string::npos);
    window.press("Start Again", "##chat");
    WAIT_FOR(window.comesTo(Stage::Ready));
    window.type(" you");
    window.enter();
    WAIT_FOR(window.says("You said hello you"));
#endif
}

TEST("a step that is opened stays under the pointer, whether the talk filled the window before or not, so a second click closes it") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    window.start();
    for (int asked = 0; asked < 3; ++asked) {
        window.chat.session()->say("ask");
        WAIT_FOR(window.asks());
        window.chat.session()->answer("yes");
        WAIT_FOR(window.comesTo(Stage::Ready));
        window.settle();
        const ImGuiWindow* entries = Window::named("##entries");
        const glm::vec2 row(entries->Rect().GetCenter().x, entries->DC.CursorMaxPos.y - ImGui::GetFrameHeight());
        window.click(row);
        window.settle();
        CHECK(Window::named("##given") != nullptr);
        window.click(row);
        CHECK(Window::named("##given") == nullptr);
        window.settle();
    }
#endif
}

TEST("a question of the agent's says first what it is for, begins at its top, and has its answers and Stop in sight") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    window.start();
    window.type("ask");
    window.enter();
    WAIT_FOR(window.asks());
    window.settle();
    CHECK(Window::named("##chat")->ContentSize.y <= Window::named("##chat")->Size.y);
    // What the person goes on typing is no key of the editor's, and none of the window's.
    CHECK(ImGui::GetIO().WantTextInput);
    CHECK(window.keepsItsQuestion());
    const std::string words = window.words();
    CHECK(words.find("The room gets its color") < words.find("the door"));
    CHECK(countIn(words, "the door") == 1);

    ImGui::SetScrollY(Window::named("##given"), 50.0f);
    window.frame();
    CHECK(Window::named("##given")->Scroll.y > 0.0f);
    window.press("Stop", "##question");
    REQUIRE(!window.chat.session()->question());
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().text == "Stopped.");
    window.chat.session()->say("ask");
    WAIT_FOR(window.asks());
    CHECK(Window::named("##given")->Scroll.y == 0.0f);

    // A click in the first moment of a question was meant for what stood there before. The first answer stands right under what is asked about.
    const auto clickAllow = [&window] {
        const ImRect given = Window::named("##given")->Rect();
        window.click({given.Min.x + 1.0f, given.Max.y + 2.0f * ImGui::GetStyle().ItemSpacing.y});
    };
    for (int i = 0; i < 4; ++i) window.frame();
    clickAllow();
    CHECK(window.chat.session()->question());
    window.settle();
    clickAllow();
    CHECK(!window.chat.session()->question());
#endif
}

TEST("while an agent works the window says at what, and what is written then comes back with a click, or goes out when it is done") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    window.start();
    window.chat.session()->say("work");
    const auto works = [&window] {
        window.frame();
        return window.chat.session()->doing() != nullptr;
    };
    WAIT_FOR(works());
    const std::string words = window.words();
    CHECK(words.find("Open the window") < words.find("Working"));
    CHECK(words.find("Working") < words.rfind("Paint the wall"));

    window.type("hello");
    window.enter();
    CHECK(window.chat.session()->waiting() == "hello");
    window.press("##back", "##waiting");
    CHECK(window.chat.session()->waiting() == "");
    window.type(" you");
    window.enter();
    CHECK(window.chat.session()->waiting() == "hello you");
    window.press("Stop", "##chat");
    WAIT_FOR(window.comesTo(Stage::Ready));
    CHECK(window.last().text == "You said hello you");
#endif
}

TEST("the editor does not wait for the program that opens an address, which can last as long as the browser") {
#if !defined(VKM_TEST_PYTHON) || defined(_WIN32)
    skip("Windows opens an address by itself");
#else
    const std::filesystem::path opened = makeComputer() / "opened";
    makeProgram(opened.parent_path() / "bin" / "xdg-open", "sleep 1; echo \"$1\" > '" + opened.string() + "'");
    const Pointer pointer;
    openLinksAside();
    ImGui::GetPlatformIO().Platform_OpenInShellFn(nullptr, "https://example.com/");
    CHECK(!std::filesystem::exists(opened));
    const auto address = [&opened] {
        std::ifstream file(opened);
        std::string line;
        std::getline(file, line);
        return line;
    };
    WAIT_FOR(address() == "https://example.com/");
#endif
}

TEST("a table in an answer stands as one, and a click on an address in it opens it") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run the agent with");
#else
    Window window(parrot());
    window.start();
    static std::string s_opened;
    ImGui::GetPlatformIO().Platform_OpenInShellFn = [](ImGuiContext*, const char* address) {
        s_opened = address;
        return true;
    };
    // What the agent says before them stands in the first cell.
    window.chat.session()->say("| Lamp |\n|---|---|\n| https://example.com/lamps | on |");
    WAIT_FOR(window.comesTo(Stage::Ready));
    window.settle();
    REQUIRE(Window::named("##table"));
    const ImRect table = Window::named("##table")->Rect();
    // The address fills the lower of its two rows.
    const ImVec2 address = ImLerp(table.Min, table.Max, ImVec2(0.5f, 0.7f));
    window.click({address.x, address.y});
    CHECK(s_opened == "https://example.com/lamps");
#endif
}
