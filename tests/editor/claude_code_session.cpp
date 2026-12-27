// What Claude Code tells by its hooks, and what the chat makes of it.

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/agent_tools.h"
#include "chat/claude_code_session.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace {

using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Stage = ChatSession::Stage;

const std::vector<ChatChoice> OFFERS = {
    {"model", "Model", {}, {}, {{"opus", "Opus", {}}, {"haiku", "Haiku", {}}}},
    {"effort", "Effort", {}, {}, {{"high", "High", {}}, {"xhigh", "Extra High", {}}}},
};

// A conversation whose Claude Code is the test.
struct Talk {
    std::string       typed;
    ClaudeCodeSession session{[this](const std::string& keys) { typed += keys; }, OFFERS};

    AgentAnswer tell(const std::string& name, json event = json::object()) {
        event["hook_event_name"] = name;
        if (!event.contains("session_id")) event["session_id"] = "s";
        return session.hear(ClaudeCodeSession::shortened(event.dump()));
    }

    // Give its status line the model @p id, called @p name, and an effort where there is one.
    void show(
        const std::string& id,
        const std::string& name,
        const std::string& effort = {},
        json more = json::object()
    ) {
        more["session_id"] = "s";
        more["model"]      = {{"id", id}, {"display_name", name}};
        if (!effort.empty()) more["effort"] = {{"level", effort}};
        CHECK(session.hear(ClaudeCodeSession::shortened(more.dump())).text.empty());
    }

    void frame(float seconds, bool drew = false) { session.update(std::chrono::duration<float>(seconds), drew); }

    void begin() { tell("SessionStart", {{"source", "startup"}}); }

    void write(const std::string& text, const std::string& message) { tell("MessageDisplay", {{"message_id", message}, {"delta", text}}); }

    // The frames of a second.
    void second() {
        for (int i = 0; i < 64; ++i) frame(1.0f / 64);
    }

    // Say words that arrive.
    void say(const std::string& words) {
        session.say(words);
        second();
        tell("UserPromptSubmit", {{"prompt", words}});
    }

    // Have a tool begin and wait for the person. Returns the hook that waits.
    AgentAnswer ask(json call, const std::string& id) {
        json begun = call;
        begun["tool_use_id"] = id;
        tell("PreToolUse", begun);
        return tell("PermissionRequest", call);
    }

    // The talk as a window shows it, an entry a line.
    std::string shown() const {
        std::string out;
        for (const ChatEntry& entry : session.entries()) {
            const char* who = entry.kind == Kind::Person ? "person: " : entry.kind == Kind::Agent ? "agent: " : entry.kind == Kind::Work ? "work: " : "note: ";
            out += who + entry.text + "\n";
        }
        return out;
    }
};

// What a hook writes now, or nothing while it waits.
std::string written(const AgentAnswer& hook) {
    if (!hook.later) return hook.text;
    AgentCall* nobody     = nullptr;  // The wait looks at none of it.
    const AgentAnswer now = hook.later(*nobody);
    return now.later ? "" : now.text;
}

json decisionOf(const AgentAnswer& hook) { return json::parse(written(hook))["hookSpecificOutput"]["decision"]; }

const json WRITES = {
    {"tool_name", "Write"},
    {"tool_input", {{"file_path", "/game/a.txt"}, {"content", "hi"}}},
    {"permission_suggestions", {{{"type", "addRules"}, {"rules", {{{"toolName", "Write"}, {"ruleContent", "/a.txt"}}}}, {"destination", "localSettings"}}}},
};

} // namespace

TEST("what is said here and in the terminal stands there once each, in the order in which it was said") {
    Talk talk;
    talk.begin();
    talk.say("One");
    talk.session.say("Two");
    CHECK(talk.session.waiting() == "Two");
    // The end of an answer can overtake its last words.
    talk.tell("Stop");
    talk.write("to one", "m1");
    talk.tell("UserPromptSubmit", {{"prompt", "Two"}});
    talk.write("to ", "m2");
    talk.write("two", "m2");
    talk.tell("Stop");
    // One that works in the background has the same hooks, and is no part of this talk.
    talk.tell("SessionStart", {{"source", "startup"}, {"session_id", "b"}});
    talk.tell("UserPromptSubmit", {{"prompt", "Elsewhere"}, {"session_id", "b"}});
    talk.tell("UserPromptSubmit", {{"prompt", "From the terminal"}});
    CHECK(talk.session.stage() == Stage::Answering);
    CHECK(talk.shown() == "person: One\nagent: to one\nperson: Two\nagent: to two\nperson: From the terminal\n");
}

TEST("nothing is typed before Claude Code has begun, as it may be asking something in the terminal") {
    Talk talk;
    talk.session.say("Hello");
    talk.frame(0.016f);
    CHECK(talk.typed.empty());
    CHECK(talk.session.stage() == Stage::Connecting);
    // One that ended before told this too late.
    talk.tell("Stop", {{"session_id", "older"}});
    CHECK(talk.typed.empty());
    talk.begin();
    talk.frame(0.3f);
    CHECK(talk.typed == "\x13\x1b[200~Hello\x1b[201~");
    talk.frame(0.016f);
    CHECK(talk.typed == "\x13\x1b[200~Hello\x1b[201~\x18\x13");
}

TEST("no word from the chat answers a question, and no question takes a word") {
    Talk talk;
    talk.begin();
    talk.say("Send a helper");
    json helper = WRITES;
    helper["agent_id"]   = "h";
    helper["agent_type"] = "Explore";
    const AgentAnswer hook = talk.ask(helper, "h1");
    talk.session.say("No, wait");
    talk.typed.clear();
    talk.tell("Stop");
    talk.second();
    REQUIRE(talk.session.question());
    CHECK(talk.typed.empty());
    CHECK(talk.session.waiting() == "No, wait");
    // It takes a moment until the question is gone in the terminal too.
    talk.session.answer("allow");
    talk.frame(0.2f);
    CHECK(talk.typed.empty());
    talk.frame(0.1f);
    CHECK(talk.typed == "\x13\x1b[200~No, wait\x1b[201~");
    // Nor right after a stop, when Claude Code may be putting the words that it did not get to back into its field.
    talk.tell("UserPromptSubmit", {{"prompt", "No, wait"}});
    talk.session.cancel();
    talk.session.say("Then this");
    talk.frame(0.5f);
    talk.typed.clear();
    talk.tell("Interrupt");
    talk.frame(0.016f);
    CHECK(talk.typed.empty());
    talk.frame(0.3f);
    CHECK(!talk.typed.empty());
}

TEST("words are sent until they are taken, and those that were not taken are not shown as said") {
    Talk talk;
    talk.begin();
    talk.session.say("One");
    talk.frame(0.3f);
    talk.typed.clear();
    talk.second();
    // A press that comes after them would send what the person was writing in the terminal.
    CHECK(talk.typed == "\x18\x13");
    talk.second();
    CHECK(talk.typed == "\x18\x13\x18\x13");
    talk.session.say("Two");
    talk.tell("UserPromptSubmit", {{"prompt", "One"}});
    talk.typed.clear();
    talk.second();
    CHECK(talk.typed.empty());
    CHECK(talk.shown() == "person: One\n");
    CHECK(talk.session.waiting() == "Two");

    talk.tell("Stop");
    for (int i = 0; i < 6; ++i) talk.second();
    CHECK(talk.session.elsewhere());
    CHECK(talk.session.stage() == Stage::Ready);
    CHECK(talk.shown() == "person: One\n");
    talk.typed.clear();
    talk.second();
    CHECK(talk.typed.empty());
    CHECK(talk.session.withdraw() == "Two");

    // The person took them back while they were on their way, so those that they say now are none of them.
    talk.session.say("Three");
    talk.frame(0.3f);
    CHECK(talk.session.withdraw() == "Three");
    talk.session.say("Four");
    talk.frame(0.3f);
    CHECK(talk.typed.find("Four") != std::string::npos);
    talk.tell("UserPromptSubmit", {{"prompt", "Four"}});
    CHECK(talk.session.waiting().empty());
}

TEST("messages that wait go out as one, and a command among them alone, so that no words are a part of it") {
    Talk talk;
    talk.begin();
    talk.say("Work");
    for (const char* words : {"One", "Two", "/clear", "Three"}) talk.session.say(words);
    CHECK(talk.session.waiting() == "One\nTwo\n/clear\nThree");
    talk.typed.clear();
    talk.tell("Stop");
    talk.frame(0.3f);
    CHECK(talk.typed == "\x13\x1b[200~One\x1b[201~\x1b[200~\nTwo\x1b[201~");
    talk.tell("UserPromptSubmit", {{"prompt", "One\nTwo"}});
    talk.typed.clear();
    talk.tell("Stop");
    talk.frame(0.3f);
    CHECK(talk.typed == "\x13\x1b[200~/clear\x1b[201~");
    talk.typed.clear();
    talk.tell("SessionStart", {{"source", "clear"}, {"session_id", "t"}});
    talk.frame(0.3f);
    CHECK(talk.typed == "\x13\x1b[200~Three\x1b[201~");
}

TEST("a helper that works in the background neither holds back what is said nor has it sent more often") {
    Talk talk;
    talk.begin();
    talk.session.say("Hello");
    const auto helped = [&talk](int fifths) {
        for (int i = 0; i < fifths; ++i) {
            talk.tell("PreToolUse", {{"agent_id", "h"}, {"agent_type", "Explore"}, {"tool_name", "Read"}, {"tool_use_id", std::to_string(i)}});
            talk.frame(0.2f);
        }
    };
    helped(2);
    CHECK(talk.typed == "\x13\x1b[200~Hello\x1b[201~");
    talk.typed.clear();
    helped(8);
    CHECK(talk.typed == "\x18\x13\x18\x13");
}

TEST("Claude Code that goes on by itself is at work again, and the start of a tool that comes after its stop is none of that") {
    const json call = {{"tool_name", "Bash"}, {"tool_input", {{"command", "make"}}}, {"prompt_id", "p"}};
    Talk talk;
    talk.begin();
    talk.say("Build it");
    talk.tell("Stop", {{"prompt_id", "p"}});
    CHECK(talk.session.stage() == Stage::Ready);
    talk.tell("PreToolUse", call);
    CHECK(talk.session.stage() == Stage::Answering);
    talk.tell("Interrupt", {{"prompt_id", "p"}});
    talk.tell("PreToolUse", call);
    CHECK(talk.session.stage() == Stage::Ready);
}

TEST("the chat follows a Claude Code that began anew before anything was said, and one that is an agent of the person's own") {
    Talk talk;
    talk.begin();
    talk.tell("SessionStart", {{"source", "startup"}, {"session_id", "t"}});
    talk.tell("UserPromptSubmit", {{"prompt", "Write"}, {"session_id", "t"}});
    CHECK(talk.session.stage() == Stage::Answering);

    Talk own;
    own.begin();
    own.say("Write");
    json call = WRITES;
    call["agent_type"] = "gardener";
    own.ask(call, "w");
    own.tell("Stop");
    CHECK(!own.session.question());
}

TEST("a command shows the terminal when it opened a menu there, until that has gone, and the chat when it did not") {
    Talk talk;
    talk.begin();
    talk.session.say("/model");
    talk.second();
    CHECK(talk.session.elsewhere());
    CHECK(talk.session.waiting().empty());
    CHECK(talk.shown().empty());
    talk.typed.clear();
    talk.second();
    CHECK(talk.typed.empty());
    talk.show("claude-opus-4-1", "Opus 4.1");
    CHECK(!talk.session.elsewhere());

    talk.session.say("/greet");
    CHECK(!talk.session.elsewhere());
    talk.frame(0.3f);
    talk.frame(0.2f);
    talk.tell("UserPromptSubmit", {{"prompt", "/greet"}});
    talk.second();
    CHECK(!talk.session.elsewhere());
    CHECK(talk.shown() == "person: /greet\n");

    // The conversation begins anew, and nothing of it waits in the terminal.
    talk.tell("Stop");
    talk.session.say("/clear");
    talk.frame(0.3f);
    talk.tell("SessionStart", {{"source", "clear"}, {"session_id", "t"}});
    talk.second();
    CHECK(!talk.session.elsewhere());
    CHECK(talk.session.waiting().empty());
    CHECK(talk.shown().empty());
}

TEST("a stop that does nothing is pressed once more, and then the terminal stands there") {
    Talk talk;
    talk.begin();
    talk.say("Write");
    talk.typed.clear();
    talk.session.cancel();
    talk.session.cancel();
    CHECK(talk.typed == "\x03");
    for (int i = 0; i < 40; ++i) {
        talk.frame(0.1f);
        talk.write("It still writes. ", "m1");
    }
    CHECK(talk.typed == "\x03\x03");
    CHECK(talk.session.stage() == Stage::Stopping);
    talk.second();
    talk.second();
    CHECK(talk.session.elsewhere());
    CHECK(talk.session.stage() == Stage::Ready);
}

TEST("words stay words in the terminal, and no sign in them is a key") {
    Talk talk;
    talk.begin();
    talk.session.say("!rm a\tb\x1b[201~\r\nb\\");
    talk.frame(0.3f);
    CHECK(talk.typed == "\x13\x1b[200~ !rm a\tb[201~\x1b[201~\x1b[200~\nb\\ \x1b[201~");

    Talk lengthy;
    lengthy.begin();
    std::string cyrillic;
    for (int i = 0; i < 500; ++i) cyrillic += "\xd0\x96";
    lengthy.session.say("a" + cyrillic);
    lengthy.frame(0.3f);
    std::string arrived = lengthy.typed.substr(1);
    for (const std::string mark : {"\x1b[200~", "\x1b[201~"}) {
        for (size_t at; (at = arrived.find(mark)) != std::string::npos;) arrived.erase(at, mark.size());
    }
    CHECK(arrived == "a" + cyrillic);
    CHECK(lengthy.typed.find("\x1b[201~\x1b[200~\xd0\x96") != std::string::npos);
}

TEST("the person allows, allows for this talk, or stops it, and one that was answered in the terminal goes") {
    Talk talk;
    talk.begin();
    talk.say("Write");
    const AgentAnswer once = talk.ask(WRITES, "w1");
    REQUIRE(talk.session.question());
    CHECK(talk.session.work("w1")->changes == "/game/a.txt\n+ hi");
    CHECK(written(once).empty());
    talk.session.answer("allow");
    CHECK(decisionOf(once) == json({{"behavior", "allow"}}));
    talk.tell("PostToolUse", {{"tool_use_id", "w1"}, {"tool_response", json::object()}});
    CHECK(talk.session.work("w1")->state == State::Done);

    const AgentAnswer always = talk.ask(WRITES, "w2");
    talk.session.answer("always");
    json held = WRITES["permission_suggestions"];
    held[0]["destination"] = "session";
    CHECK(decisionOf(always)["updatedPermissions"] == held);

    const AgentAnswer there = talk.ask(WRITES, "w3");
    talk.tell("PostToolUse", {{"tool_use_id", "w3"}, {"tool_response", json::object()}});
    CHECK(!talk.session.question());
    CHECK(written(there) == "{}");

    const AgentAnswer no = talk.ask(WRITES, "w4");
    talk.session.cancel();
    CHECK(decisionOf(no) == json({{"behavior", "deny"}, {"interrupt", true}}));
    CHECK(talk.session.work("w4")->state == State::Stopped);
    // It was on its way when the person pressed Stop.
    CHECK(decisionOf(talk.ask(WRITES, "late"))["behavior"] == "deny");
    CHECK(decisionOf(talk.ask({{"tool_name", "AskUserQuestion"}, {"tool_input", {{"questions", {{{"question", "Color?"}}}}}}}, "later"))["behavior"] == "deny");
    CHECK(talk.typed.find('\x03') == std::string::npos);
    talk.tell("Interrupt");
    talk.say("Go on");

    // Each says in words what it is, and a command does so itself.
    const AgentAnswer runs = talk.ask({{"tool_name", "Bash"}, {"tool_input", {{"command", "touch a.txt"}}}}, "w5");
    CHECK(talk.session.work("w5")->text == "touch a.txt");
    const AgentAnswer plans = talk.ask({{"tool_name", "ExitPlanMode"}, {"tool_input", {{"plan", "Dig"}}}}, "w6");
    CHECK(talk.session.work("w6")->text == "Its plan");
    CHECK(talk.session.work("w6")->detail == "Dig");
}

TEST("always is offered with what it allows in its name, and not where nobody can say what that is") {
    const json npm    = {{"type", "addRules"}, {"rules", {{{"toolName", "Bash"}, {"ruleContent", "npm test"}}}}};
    const json two    = {{"type", "addRules"}, {"rules", {{{"toolName", "WebFetch"}, {"ruleContent", "domain:a.com"}}, {{"toolName", "mcp__vkm__edit"}}}}};
    const json folder = {{"type", "addDirectories"}, {"directories", {"/art"}}};
    const json edits  = {{"type", "setMode"}, {"mode", "acceptEdits"}};
    struct Row {
        json        offered;
        std::string name;
        std::string tip;
    };
    for (const Row& row : std::vector<Row>{
        {json::array({npm}),           "Always Allow Bash(npm test)",                  "Bash(npm test)"},
        {json::array({two}),           "Always Allow WebFetch(domain:a.com) and More", "WebFetch(domain:a.com)\nedit"},
        {json::array({folder, edits}), "Allow All Edits",                              "Work in the folder /art\nChange each file in the project, also by commands such as cp, mv and rm"},
        {json::array({npm, {{"type", "setMode"}, {"mode", "aModeOfTomorrow"}}}), "", ""},
        {json::array(), "", ""},
    }) {
        json call = WRITES;
        call["permission_suggestions"] = row.offered;
        Talk talk;
        talk.begin();
        talk.say("Write");
        const AgentAnswer hook = talk.ask(call, "w");
        REQUIRE(talk.session.question());
        const auto& options = talk.session.question()->options;
        CHECK(options.front().name == "Allow");
        REQUIRE(options.size() == (row.name.empty() ? 1 : 2));
        if (row.name.empty()) continue;
        CHECK(options[1].name == row.name);
        CHECK(options[1].tip == "Until this conversation ends:\n" + row.tip);
    }
}

TEST("it asks what it wants to know one after the other, and takes a choice or words") {
    const json asks = {{"tool_name", "AskUserQuestion"}, {"tool_input", {{"questions", {
        {{"question", "Color?"}, {"options", {{{"label", "Red"}}, {{"label", "Blue"}}}}, {"multiSelect", true}},
        {{"question", "Name?"}, {"options", json::array()}},
    }}}}};
    Talk talk;
    talk.begin();
    talk.say("Ask");
    const AgentAnswer hook = talk.ask(asks, "q");
    REQUIRE(talk.session.question());
    CHECK(talk.session.question()->words == "Color?");
    CHECK(talk.session.question()->several);
    talk.session.say("And a lamp");
    CHECK(talk.session.waiting() == "And a lamp");
    talk.session.answer("Blue");
    CHECK(talk.session.question()->words == "Name?");
    CHECK(!talk.session.question()->several);
    CHECK(written(hook).empty());
    talk.session.answer("refuse");
    CHECK(!talk.session.question());
    CHECK(decisionOf(hook)["updatedInput"]["answers"] == json({{"Color?", "Blue"}, {"Name?", "refuse"}}));
    CHECK(decisionOf(hook)["updatedInput"]["questions"].size() == 2);
}

TEST("what a helper asks waits for the person, also once the answer has ended") {
    Talk talk;
    talk.begin();
    talk.say("Send two");
    json helper = WRITES;
    helper["agent_id"]   = "h";
    helper["agent_type"] = "Explore";
    const AgentAnswer first  = talk.ask(helper, "h1");
    const AgentAnswer second = talk.ask(helper, "h2");
    const AgentAnswer own    = talk.ask(WRITES, "w");
    talk.tell("Stop");
    CHECK(talk.session.stage() == Stage::Ready);
    CHECK(written(own) == "{}");
    CHECK(talk.session.work("h1")->state == State::Runs);
    talk.session.answer("allow");
    CHECK(!written(first).empty());
    CHECK(written(second).empty());
    REQUIRE(talk.session.question());

    // Stop also ends what the agent itself is at, which no answer to its helper does.
    talk.tell("UserPromptSubmit", {{"prompt", "Go on"}});
    talk.typed.clear();
    talk.session.cancel();
    CHECK(decisionOf(second)["behavior"] == "deny");
    CHECK(talk.typed.empty());
    talk.second();
    CHECK(talk.typed == "\x03");
}

TEST("no hook waits for an answer once the talk is over") {
    AgentAnswer left;
    {
        Talk talk;
        talk.begin();
        talk.say("Send a helper");
        json helper = WRITES;
        helper["agent_id"]   = "h";
        helper["agent_type"] = "Explore";
        const AgentAnswer ended = talk.ask(helper, "h1");
        talk.session.end("Claude Code has ended.");
        CHECK(written(ended) == "{}");

        Talk dropped;
        dropped.begin();
        dropped.say("Write");
        left = dropped.ask(WRITES, "w");
    }
    CHECK(written(left) == "{}");
}

TEST("Claude Code gets a hook for each event that is taken in, and leave to use the tools that only read") {
    const json settings = ClaudeCodeSession::settings("/engine/editor", 4711);
    for (const AgentTool& tool : agentTools()) {
        const json& allowed = settings["permissions"]["allow"];
        CHECK((std::find(allowed.begin(), allowed.end(), std::string("mcp__vkm__") + tool.name) != allowed.end()) == tool.reads);
    }
    CHECK(settings["hooks"].size() == 12);
    for (const auto& [name, hooks] : settings["hooks"].items()) {
        const json& hook = hooks[0]["hooks"][0];
        CHECK(hook["command"] == "/engine/editor");
        CHECK(hook["args"] == json({"--hook", "4711"}));
        CHECK(hook["timeout"] == 24 * 60 * 60);
    }
    // Each shell reads it the same, also where the engine lies in a folder with a space in its name.
    CHECK(ClaudeCodeSession::settings("/my engine/editor", 4711)["statusLine"] == json({{"type", "command"}, {"command", "editor --hook 4711"}}));
}

TEST("a choice shows what the status of Claude Code tells, by the name that it gives, and none stands there of which it tells nothing") {
    Talk talk;
    CHECK(talk.session.choices().empty());
    // It can come before the event that it has begun.
    talk.show("claude-opus-4-1", "Opus 4.1", "xhigh");
    REQUIRE(talk.session.choices().size() == 2);
    CHECK(talk.session.choices()[0].current == "opus");
    CHECK(talk.session.choices()[0].values[0].name == "Opus 4.1");
    CHECK(talk.session.choices()[0].values[1].name == "Haiku");
    CHECK(talk.session.choices()[1].current == "xhigh");
    CHECK(talk.session.choices()[1].values[1].name == "Extra High");
    CHECK(talk.session.stage() == Stage::Connecting);

    // A model without an effort, which the list does not have.
    talk.begin();
    talk.show("my-own", "My Own");
    REQUIRE(talk.session.choices().size() == 1);
    CHECK(talk.session.choices()[0].current == "my-own");
    REQUIRE(talk.session.choices()[0].values.size() == 3);
    CHECK(talk.session.choices()[0].values[2].name == "My Own");
}

TEST("what is picked is typed as a command, and the terminal comes only where Claude Code asks something first") {
    Talk talk;
    talk.begin();
    talk.show("claude-opus-4-1", "Opus 4.1", "high");
    talk.session.choose("effort", "high");
    CHECK(talk.session.waiting().empty());
    talk.session.choose("effort", "xhigh");
    talk.second();
    talk.session.choose("effort", "xhigh");
    CHECK(talk.session.waiting() == "/effort xhigh");
    CHECK(talk.typed.find("/effort xhigh") != std::string::npos);
    CHECK(talk.session.choices()[1].current == "high");
    // One more press would send what the person was writing in the terminal.
    talk.typed.clear();
    talk.frame(0.5f);
    CHECK(talk.typed.empty());
    talk.show("claude-opus-4-1", "Opus 4.1", "xhigh");
    CHECK(talk.session.waiting().empty());
    talk.second();
    talk.second();
    CHECK(!talk.session.elsewhere());
    CHECK(talk.session.entries().empty());

    // The last one counts, also where it was picked before.
    for (const char* effort : {"high", "xhigh", "high"}) talk.session.choose("effort", effort);
    CHECK(talk.session.waiting() == "/effort high\n/effort xhigh\n/effort high");
    for (const char* effort : {"high", "xhigh", "high"}) {
        talk.second();
        talk.show("claude-opus-4-1", "Opus 4.1", effort);
    }
    CHECK(talk.session.waiting().empty());

    // Whether to switch in the middle of a talk. What is said meanwhile waits, also when the person says no.
    talk.session.choose("model", "haiku");
    talk.session.choose("model", "opus");
    CHECK(talk.session.waiting() == "/model haiku\n/model opus");
    talk.session.withdraw();
    talk.session.choose("model", "haiku");
    talk.session.say("Hello");
    talk.second();
    CHECK(!talk.session.elsewhere());
    // One that tells nothing new, as after an answer.
    talk.show("claude-opus-4-1", "Opus 4.1", "high");
    talk.second();
    talk.second();
    CHECK(talk.session.elsewhere());
    CHECK(talk.session.inMenu());
    CHECK(talk.session.waiting() == "Hello");
    talk.show("claude-opus-4-1", "Opus 4.1", "high");
    CHECK(!talk.session.elsewhere());
    talk.typed.clear();
    talk.second();
    CHECK(talk.typed.find("Hello") != std::string::npos);
    talk.tell("UserPromptSubmit", {{"prompt", "Hello"}});
    talk.tell("Stop");

    talk.session.choose("model", "haiku");
    for (int i = 0; i < 3; ++i) talk.second();
    CHECK(talk.session.elsewhere());
    talk.show("claude-haiku-4-5-20251001", "Haiku 4.5");
    CHECK(!talk.session.elsewhere());
    CHECK(talk.session.choices()[0].current == "haiku");
}

TEST("what is left of the talk and of the account is what the status tells, and the rest is not made up") {
    Talk talk;
    talk.begin();
    talk.show("claude-opus-4-1", "Opus 4.1", {}, {{"context_window", {{"used_percentage", nullptr}}}, {"cost", {{"total_cost_usd", 0}}}});
    CHECK(!talk.session.usage().memory);
    CHECK(talk.session.usage().limits.empty());
    CHECK(talk.session.usage().cost.empty());

    const json limits = {{"seven_day", {{"used_percentage", 43.5}, {"resets_at", 1799035200}}}, {"five_hour", {{"used_percentage", 104}}}};
    talk.show("claude-opus-4-1", "Opus 4.1", {}, {{"context_window", {{"used_percentage", 8}}}, {"rate_limits", limits}, {"cost", {{"total_cost_usd", 1.234}}}});
    const ChatUsage& usage = talk.session.usage();
    REQUIRE(usage.memory);
    CHECK_NEAR(*usage.memory, 0.92f, 1e-5f);
    REQUIRE(usage.limits.size() == 2);
    CHECK(usage.limits[0].name == "5 hours");
    CHECK(usage.limits[0].left == 0.0f);
    CHECK(usage.limits[0].resets == 0);
    CHECK_NEAR(usage.limits[1].left, 0.565f, 1e-5f);
    CHECK(usage.limits[1].resets == 1799035200);
    CHECK(usage.cost == "$1.23");
}

TEST("a picture that a tool gave does not reach the frame, and a question reaches it whole") {
    const std::string lengthy(300 * 1024, 'A');
    const json picture = {{"type", "image"}, {"source", {{"type", "base64"}, {"data", lengthy}}}};
    const json look    = {{"hook_event_name", "PostToolUse"}, {"tool_response", {{{"type", "text"}, {"text", "2 benches"}}, picture}}};
    const json heard   = ClaudeCodeSession::shortened(look.dump());
    CHECK(heard["tool_response"][0]["text"] == "2 benches");
    CHECK(heard.dump().size() < 1000);

    // The work was told of before without all of its words, and is not told of twice.
    Talk talk;
    talk.begin();
    talk.say("Write");
    json writes = WRITES;
    writes["tool_input"]["content"] = lengthy;
    const AgentAnswer hook = talk.ask(writes, "w");
    REQUIRE(talk.session.question());
    CHECK(talk.session.question()->work == "w");
    CHECK(talk.session.work("w")->changes == "/game/a.txt\n+ " + lengthy);
}

TEST("the chat says when Claude Code waits for the person in its terminal") {
    Talk talk;
    // Nothing is drawn yet, as on a slow computer.
    talk.frame(5.0f);
    talk.frame(5.0f);
    CHECK(!talk.session.elsewhere());
    talk.frame(0.1f, true);
    talk.frame(1.5f);
    talk.frame(0.1f, true);
    talk.frame(1.5f);
    CHECK(!talk.session.elsewhere());
    talk.frame(1.0f);
    CHECK(talk.session.elsewhere());
    talk.begin();
    CHECK(!talk.session.elsewhere());

    // Only the terminal has a question of the sandbox. What a helper does meanwhile does not take it away.
    talk.say("Hello");
    talk.tell("Notification", {{"notification_type", "permission_prompt"}});
    CHECK(talk.session.elsewhere());
    talk.tell("PostToolUse", {{"agent_id", "h"}, {"tool_use_id", "h1"}});
    talk.show("claude-opus-4-1", "Opus 4.1");
    CHECK(talk.session.elsewhere());
    talk.tell("Stop");
    CHECK(!talk.session.elsewhere());
    // Nobody has touched the menu yet.
    talk.session.say("/model");
    talk.second();
    talk.tell("Notification", {{"notification_type", "idle_prompt"}});
    CHECK(talk.session.elsewhere());

    Talk refused;
    refused.session.end("It has ended.");
    CHECK(refused.session.elsewhere());
}
