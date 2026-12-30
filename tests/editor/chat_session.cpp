// What the AI Chat and an agent say to each other, and how an agent's Markdown is read.

#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "chat/acp_session.h"
#include "chat/chat_text.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace {

using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Stage = ChatSession::Stage;
using Step  = ChatStep::State;
using Style = ChatSpan::Style;

// A conversation whose agent is the test.
struct Talk {
    std::vector<json> sent;
    AcpSession        session{{"/game", {"/engine/vkm", {"mcp", "/game"}}}, [this](const std::string& line) {
        CHECK(line.find('\n') == std::string::npos);
        sent.push_back(json::parse(line));
    }};

    void hear(json message) {
        message["jsonrpc"] = "2.0";
        session.hear(message.dump());
    }

    // Answer the last request.
    void result(const json& result) { hear({{"id", sent.back()["id"]}, {"result", result}}); }
    void error(int code, const std::string& words) {
        hear({{"id", sent.back()["id"]}, {"error", {{"code", code}, {"message", words}}}});
    }

    // The person's words in the last request.
    json said() { return sent.back()["params"]["prompt"][0]["text"]; }

    void news(const json& update) { hear({{"method", "session/update"}, {"params", {{"sessionId", "s"}, {"update", update}}}}); }
    void piece(const std::string& text, const std::string& message) {
        news({{"sessionUpdate", "agent_message_chunk"}, {"messageId", message}, {"content", {{"type", "text"}, {"text", text}}}});
    }

    // The outcome of a question of the agent's that no option answers.
    static json unanswered() { return {{"outcome", {{"outcome", "cancelled"}}}}; }

    void begin() {
        result({{"protocolVersion", 1}, {"agentInfo", {{"name", "a"}, {"title", "Agent A"}}}});
        result({{"sessionId", "s"}});
    }

    // Have the agent wait to be allowed the work "w", with the number @p request.
    void mayI(int request) {
        const json call = {{"toolCallId", "w"}, {"title", "Write main.cpp"}};
        const json options = {
            {{"optionId", "yes"}, {"name", "Allow"}, {"kind", "allow_once"}},
            {{"optionId", "no"}, {"name", "Refuse"}, {"kind", "reject_once"}},
        };
        hear({{"id", request}, {"method", "session/request_permission"}, {"params", {{"toolCall", call}, {"options", options}}}});
    }
};

// The words, with signs round those of a style. After those of a link stands its address.
std::string wordsIn(const std::vector<ChatSpan>& spans) {
    std::string words;
    for (const ChatSpan& span : spans) {
        const char* sign = span.style == Style::Strong ? "*" : span.style == Style::Code ? "`" : "";
        words += span.style == Style::Link ? "{" + span.text + "|" + span.href + "}" : sign + span.text + sign;
    }
    return words;
}

std::string wordsIn(const ChatBlock& block) {
    std::string words = block.code + wordsIn(block.spans);
    for (const std::vector<ChatBlock::Cell>& row : block.rows) {
        words += '/';
        for (const ChatBlock::Cell& cell : row) words += "<" + wordsIn(cell) + ">";
    }
    return words;
}

} // namespace

TEST("a conversation begins in the project, with the editor's tools for the agent") {
    Talk talk;
    REQUIRE(talk.sent.size() == 1);
    CHECK(talk.sent[0]["method"] == "initialize");
    CHECK(talk.sent[0]["params"]["protocolVersion"] == 1);
    CHECK(talk.sent[0]["params"]["clientCapabilities"]["terminal"] == false);
    CHECK(talk.session.stage() == Stage::Connecting);

    talk.begin();
    REQUIRE(talk.sent.size() == 2);
    CHECK(talk.session.name() == "Agent A");
    CHECK(talk.session.stage() == Stage::Ready);
    CHECK(talk.sent[1]["method"] == "session/new");
    CHECK(talk.sent[1]["params"]["cwd"] == "/game");
    const json& server = talk.sent[1]["params"]["mcpServers"][0];
    CHECK(server["command"] == "/engine/vkm");
    CHECK(server["args"] == json({"mcp", "/game"}));

    Talk newer;
    newer.result({{"protocolVersion", 2}});
    CHECK(newer.session.stage() == Stage::Ended);
    CHECK(newer.session.entries().back().text.find("version 2") != std::string::npos);

    Talk lost;
    lost.result({{"protocolVersion", 1}});
    lost.result(json::object());
    CHECK(lost.session.stage() == Stage::Ended);
}

TEST("what an agent says comes in pieces of one message, and what it does is one entry that goes on") {
    Talk talk;
    talk.begin();
    talk.session.say("Make it rain");
    CHECK(talk.session.stage() == Stage::Answering);
    const json prompt = talk.sent.back();
    CHECK(prompt["method"] == "session/prompt");
    CHECK(prompt["params"]["prompt"][0]["text"] == "Make it rain");

    talk.piece("I look ", "1");
    talk.piece("at the sky.", "1");
    const json given = {{"file", "rain.cpp"}, {"lines", {"a\nb", 7}}, {"fast", true}, {"description", "Make drops fall"}};
    const json why   = {{"type", "content"}, {"content", {{"type", "text"}, {"text", "Make drops fall"}}}};
    talk.news({{"sessionUpdate", "tool_call"}, {"toolCallId", "w"}, {"title", "Edit rain.cpp"}, {"status", "in_progress"}, {"rawInput", given}, {"content", {why}}});
    CHECK(talk.session.work("w")->detail.empty());
    talk.piece("Done.", "2");
    const json diff = {{"type", "diff"}, {"path", "rain.cpp"}, {"oldText", "a\nb\nc"}, {"newText", "a\nB\nc"}};
    const json text = {{"type", "content"}, {"content", {{"type", "text"}, {"text", "1 file"}}}};
    talk.news({{"sessionUpdate", "tool_call_update"}, {"toolCallId", "w"}, {"status", "completed"}, {"content", {diff, text}}});
    talk.result({{"stopReason", "end_turn"}});

    const std::vector<ChatEntry>& entries = talk.session.entries();
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].kind == Kind::Person);
    CHECK(entries[0].text == "Make it rain");
    CHECK(entries[1].text == "I look at the sky.");
    CHECK(entries[2].kind == Kind::Work);
    CHECK(entries[2].text == "Edit rain.cpp");
    CHECK(entries[2].state == State::Done);
    CHECK(entries[2].why == "Make drops fall");
    CHECK(entries[2].given == "fast: true\nfile: rain.cpp\nlines:\n  a\nb\n  7");
    CHECK(entries[2].detail == "1 file");
    CHECK(entries[2].changes == "rain.cpp\n- b\n+ B");
    CHECK(entries[3].text == "Done.");
    CHECK(talk.session.stage() == Stage::Ready);

    // Of a command of several lines a row shows the first. The rest is with what it is given, also of an agent that gives nothing else.
    talk.news({{"sessionUpdate", "tool_call"}, {"toolCallId", "c"}, {"title", "cd game\nvkm build"}});
    CHECK(talk.session.work("c")->text == "cd game");
    CHECK(talk.session.work("c")->given == "cd game\nvkm build");
    talk.news({{"sessionUpdate", "tool_call_update"}, {"toolCallId", "c"}, {"title", "cd game\nvkm build"}, {"rawInput", {{"command", "cd game"}}}});
    talk.news({{"sessionUpdate", "tool_call_update"}, {"toolCallId", "c"}, {"title", "cd game\nvkm build"}});
    CHECK(talk.session.work("c")->given == "command: cd game");
}

TEST("a tool of the editor's is called by what it does, in each way that an agent writes its name") {
    Talk talk;
    talk.begin();
    const auto call = [&talk](const char* id, json update) {
        update["sessionUpdate"] = "tool_call_update";
        update["toolCallId"]    = id;
        talk.news(update);
        return *talk.session.work(id);
    };
    const json bench   = {{"title", "A bench"}, {"lines", {7}}};
    const json wrapped = {{"server", "vkm"}, {"tool", "edit"}, {"arguments", bench}};

    // What the tool is given can come after its name, which is not said again then.
    CHECK(call("a", {{"title", "vkm: edit"}, {"rawInput", json::object()}}).text == "edit");
    const ChatEntry filled = call("a", {{"rawInput", bench}});
    CHECK(filled.text == "edit: A bench");
    CHECK(filled.given == "lines:\n  7");
    // It can also come once, and the name again at the end.
    CHECK(call("b", {{"title", "vkm: edit"}, {"rawInput", wrapped}}).given == "lines:\n  7");
    CHECK(call("b", {{"title", "vkm: edit"}, {"status", "completed"}}).text == "edit: A bench");
    CHECK(call("c", {{"title", "vkm_edit"}, {"rawInput", bench}}).text == "edit: A bench");
    CHECK(call("d", {{"title", "mcp__vkm__look"}}).text == "look");

    // Another title stays as it is, and what is given with it is shown whole.
    for (const char* title : {"vkm build", "vkm_editor", "github: edit", "edit(title: A bench)"}) {
        const ChatEntry other = call("e", {{"title", title}, {"rawInput", bench}});
        CHECK(other.text == title);
        CHECK(other.given == "lines:\n  7\ntitle: A bench");
    }
    CHECK(call("f", {{"title", "gate: call"}, {"rawInput", wrapped}}).given.find("tool: edit") != std::string::npos);

    // What came of it can stand in the tool server's own answer alone.
    const json made = {{"content", {{{"type", "text"}, {"text", "Made 'Bench'"}}, {{"type", "image"}}}}};
    CHECK(call("g", {{"title", "vkm: edit"}, {"rawOutput", {{"result", made}, {"error", nullptr}}}}).detail == "Made 'Bench'\n(image)");
    CHECK(call("g", {{"title", "vkm: edit"}, {"rawOutput", {{"result", nullptr}, {"error", {{"message", "no such mesh"}}}}}}).detail == "no such mesh");
}

TEST("an agent's plan changes where it stands, and what the agent is at is the step under way or else its newest work") {
    Talk talk;
    talk.begin();
    const auto step  = [](const char* words, const char* status) { return json{{"content", words}, {"priority", "medium"}, {"status", status}}; };
    const auto plan  = [&talk](const json& steps) { talk.news({{"sessionUpdate", "plan"}, {"entries", steps}}); };
    const auto doing = [&talk] { return talk.session.doing() ? *talk.session.doing() : "nothing"; };
    const std::vector<ChatEntry>& entries = talk.session.entries();

    talk.session.say("Make it rain");
    CHECK(doing() == "nothing");
    plan(json::array({step("Look at the sky", "pending"), step("Add the rain", "pending")}));
    talk.news({{"sessionUpdate", "tool_call"}, {"toolCallId", "w"}, {"title", "Read sky.cpp"}});
    CHECK(doing() == "Read sky.cpp");
    plan(json::array({step("Look at the sky", "completed"), step("Add the rain", "in_progress")}));
    CHECK(doing() == "Add the rain");
    REQUIRE(entries.size() == 3);
    CHECK(entries[1].kind == Kind::Plan);
    REQUIRE(entries[1].steps.size() == 2);
    CHECK(entries[1].steps[0].text == "Look at the sky");
    CHECK(entries[1].steps[0].state == Step::Done);

    // Nothing is under way once the agent is done. After new words of the person it is another plan.
    talk.result({{"stopReason", "end_turn"}});
    CHECK(entries[1].steps[1].state == Step::Ahead);
    talk.session.say("And snow");
    plan(json::array({step("Add the snow", "in_progress")}));
    REQUIRE(entries.size() == 5);
    CHECK(entries[1].steps.size() == 2);
    CHECK(doing() == "Add the snow");
    plan(json::array());
    CHECK(entries.size() == 5);
    CHECK(doing() == "nothing");
}

TEST("words said while an agent works wait, and go out once it is ready") {
    Talk talk;
    talk.session.say("Look round");
    talk.begin();
    CHECK(talk.said() == "Look round");

    talk.session.say("Make it rain");
    talk.session.say("And snow");
    CHECK(talk.said() == "Look round");
    CHECK(talk.session.waiting() == "Make it rain\nAnd snow");
    talk.result({{"stopReason", "end_turn"}});
    CHECK(talk.said() == "Make it rain\nAnd snow");
    CHECK(talk.session.entries().back().text == "Make it rain\nAnd snow");
    CHECK(talk.session.waiting().empty());

    // After a Stop too, though not before the agent has said that it left its work.
    const json prompt = talk.sent.back();
    talk.session.say("Make it dry");
    talk.session.cancel();
    CHECK(talk.sent.back()["method"] == "session/cancel");
    talk.hear({{"id", prompt["id"]}, {"result", {{"stopReason", "cancelled"}}}});
    CHECK(talk.said() == "Make it dry");

    talk.session.say("Try again");
    talk.error(-32603, "Too busy");
    CHECK(talk.said() == "Try again");

    // The person has them back before they are said.
    talk.session.say("Never mind");
    CHECK(talk.session.withdraw() == "Never mind");
    talk.result({{"stopReason", "end_turn"}});
    CHECK(talk.said() == "Try again");
    CHECK(talk.session.stage() == Stage::Ready);

    // A command goes out alone, as the words behind it would be a part of it.
    for (const char* words : {"Look", "/compact", "Then sing"}) {
        talk.session.say(words);
    }
    for (const char* words : {"Look", "/compact", "Then sing"}) {
        CHECK(talk.said() == words);
        talk.result({{"stopReason", "end_turn"}});
    }

    talk.session.say("Go on");
    talk.session.say("And on");
    talk.session.end("Gone.");
    CHECK(talk.session.waiting() == "And on");
}

TEST("an agent waits for the person's answer, and Stop refuses all that it waits for") {
    Talk talk;
    talk.begin();
    talk.session.say("Go");
    talk.mayI(7);
    talk.mayI(8);
    REQUIRE(talk.session.question());
    CHECK(talk.session.work(talk.session.question()->work)->text == "Write main.cpp");
    CHECK(talk.session.question()->options[0].once);
    CHECK(!talk.session.question()->options[1].once);

    talk.session.answer("yes");
    CHECK(talk.sent.back()["id"] == 7);
    CHECK(talk.sent.back()["result"]["outcome"] == json({{"outcome", "selected"}, {"optionId", "yes"}}));
    REQUIRE(talk.session.question());

    const json prompt = talk.sent[2];
    talk.session.cancel();
    CHECK(!talk.session.question());
    CHECK(talk.sent.back()["id"] == 8);
    CHECK(talk.sent.back()["result"] == Talk::unanswered());
    CHECK(talk.sent[talk.sent.size() - 2]["method"] == "session/cancel");
    CHECK(!talk.sent[talk.sent.size() - 2].contains("id"));

    // It is done only when it says so. A question that was on its way is not asked.
    CHECK(talk.session.stage() == Stage::Stopping);
    talk.mayI(9);
    CHECK(!talk.session.question());
    CHECK(talk.sent.back()["id"] == 9);
    CHECK(talk.sent.back()["result"] == Talk::unanswered());
    talk.hear({{"id", prompt["id"]}, {"result", {{"stopReason", "cancelled"}}}});
    CHECK(talk.session.stage() == Stage::Ready);
    CHECK(talk.session.work("w")->state == State::Stopped);
    CHECK(talk.session.entries().back().text == "Stopped.");

    // Some give an error instead, which is none.
    talk.session.say("Go");
    const json second = talk.sent.back();
    talk.session.cancel();
    talk.hear({{"id", second["id"]}, {"error", {{"code", -32603}, {"message", "Aborted"}}}});
    CHECK(talk.session.stage() == Stage::Ready);
    CHECK(talk.session.entries().back().text == "Stopped.");

    // One that ends without the answer it asked for.
    talk.session.say("Go");
    const json third = talk.sent.back();
    talk.mayI(10);
    talk.hear({{"id", third["id"]}, {"result", {{"stopReason", "end_turn"}}}});
    CHECK(!talk.session.question());
    CHECK(talk.sent.back()["result"] == Talk::unanswered());
}

TEST("an agent that wants a login goes on after it, and one that cannot log in from here says what to do") {
    Talk talk;
    const json browser  = {{"id", "web"}, {"name", "Log in"}, {"description", "Opens a browser"}};
    const json terminal = {{"id", "tty"}, {"name", "In a terminal"}, {"type", "terminal"}};
    talk.result({{"protocolVersion", 1}, {"authMethods", {browser, terminal}}});
    talk.error(-32000, "No account is set up");
    CHECK(talk.session.entries().back().text == "No account is set up");
    REQUIRE(talk.session.stage() == Stage::Login);
    REQUIRE(talk.session.logins().size() == 1);

    talk.session.login("web");
    CHECK(talk.sent.back()["method"] == "authenticate");
    CHECK(talk.sent.back()["params"]["methodId"] == "web");
    talk.error(-32603, "The window was closed");
    CHECK(talk.session.stage() == Stage::Login);
    CHECK(talk.session.entries().back().text == "The window was closed");
    talk.session.login("web");
    talk.result(json::object());
    CHECK(talk.sent.back()["method"] == "session/new");
    talk.result({{"sessionId", "s"}});
    CHECK(talk.session.stage() == Stage::Ready);

    // In the middle of a conversation it hears the last words again, and then those that waited.
    talk.session.say("Make it rain");
    talk.session.say("And snow");
    const json said = talk.sent.back()["params"];
    talk.error(-32000, "The login has ended");
    REQUIRE(talk.session.stage() == Stage::Login);
    talk.session.login("web");
    talk.result(json::object());
    CHECK(talk.sent.back()["params"] == said);
    CHECK(talk.session.stage() == Stage::Answering);
    talk.result({{"stopReason", "end_turn"}});
    CHECK(talk.said() == "And snow");

    Talk bare;
    bare.result({{"protocolVersion", 1}, {"authMethods", {terminal}}});
    bare.error(-32000, "Sign in with a key");
    CHECK(bare.session.stage() == Stage::Ended);
    CHECK(bare.session.entries().back().text.find("Sign in with a key") == 0);
    CHECK(bare.session.entries().back().text.find("the editor cannot give it") != std::string::npos);
}

TEST("a choice of the agent's shows what the agent says counts, in a list or in groups") {
    Talk talk;
    const json fast   = {{"value", "f"}, {"name", "Fast"}};
    const json clever = {{"value", "c"}, {"name", "Clever"}};
    const json model  = {{"id", "model"}, {"name", "Model"}, {"currentValue", "f"}, {"options", {fast, clever}}};
    const json groups = {{{"group", "x"}, {"name", "X"}, {"options", {fast}}}, {{"group", "y"}, {"name", "Y"}, {"options", {clever}}}};
    talk.result({{"protocolVersion", 1}});
    talk.result({{"sessionId", "s"}, {"configOptions", {model, {{"id", "mode"}, {"name", "Mode"}, {"currentValue", "c"}, {"options", groups}}}}});
    REQUIRE(talk.session.choices().size() == 2);
    CHECK(talk.session.choices()[0].current == "f");
    REQUIRE(talk.session.choices()[1].values.size() == 2);
    CHECK(talk.session.choices()[1].values[1].name == "Clever");

    talk.session.choose("model", "c");
    CHECK(talk.sent.back()["params"] == json({{"sessionId", "s"}, {"configId", "model"}, {"value", "c"}}));
    CHECK(talk.session.choices()[0].current == "f");
    json changed = model;
    changed["currentValue"] = "c";
    talk.result({{"configOptions", {changed}}});
    REQUIRE(talk.session.choices().size() == 1);
    CHECK(talk.session.choices()[0].current == "c");
}

TEST("an agent that has the older form of a choice shows its model and its mode, and takes another") {
    Talk talk;
    const json models = {{"currentModelId", "f"}, {"availableModels", {{{"modelId", "f"}, {"name", "Fast"}}, {{"modelId", "c"}, {"name", "Clever"}, {"description", "Slow"}}}}};
    const json modes  = {{"currentModeId", "ask"}, {"availableModes", {{{"id", "ask"}, {"name", "Asks"}}, {{"id", "plan"}, {"name", "Plans"}}}}};
    talk.result({{"protocolVersion", 1}});
    talk.result({{"sessionId", "s"}, {"models", models}, {"modes", modes}});
    const std::vector<ChatChoice>& choices = talk.session.choices();
    REQUIRE(choices.size() == 2);
    CHECK(choices[0].name == "Model");
    CHECK(choices[0].current == "f");
    CHECK(choices[0].values[1].tip == "Slow");
    CHECK(choices[1].current == "ask");

    // It counts once the agent has agreed, which its answer says by no word.
    talk.session.choose(choices[0].id, "c");
    CHECK(talk.sent.back()["method"] == "session/set_model");
    CHECK(talk.sent.back()["params"] == json({{"sessionId", "s"}, {"modelId", "c"}}));
    CHECK(choices[0].current == "f");
    talk.result(json::object());
    CHECK(choices[0].current == "c");
    talk.session.choose(choices[1].id, "plan");
    CHECK(talk.sent.back()["params"] == json({{"sessionId", "s"}, {"modeId", "plan"}}));
    talk.error(-32603, "Not now");
    CHECK(choices[1].current == "ask");
    CHECK(talk.session.entries().back().text == "Not now");
    talk.news({{"sessionUpdate", "current_mode_update"}, {"currentModeId", "plan"}});
    CHECK(choices[1].current == "plan");

    // One that has both forms means the general one.
    Talk both;
    both.result({{"protocolVersion", 1}});
    both.result({{"sessionId", "s"}, {"models", models}, {"configOptions", json::array()}});
    CHECK(both.session.choices().empty());
}

TEST("an agent says what is left of the talk and of the account, and is asked for the second only where it offers that") {
    Talk talk;
    talk.begin();
    CHECK(talk.sent.back()["method"] == "session/new");
    CHECK(!talk.session.usage().memory);
    talk.news({{"sessionUpdate", "usage_update"}, {"used", 50000}, {"size", 200000}, {"cost", {{"amount", 0.421}, {"currency", "USD"}}}});
    REQUIRE(talk.session.usage().memory);
    CHECK(*talk.session.usage().memory == 0.75f);
    CHECK(talk.session.usage().cost == "$0.42");
    talk.news({{"sessionUpdate", "usage_update"}, {"used", 0}, {"size", 0}, {"cost", {{"amount", 2}, {"currency", "EUR"}}}});
    CHECK(*talk.session.usage().memory == 0.75f);
    CHECK(talk.session.usage().cost == "2.00 EUR");

    Talk limited;
    limited.result({{"protocolVersion", 1}, {"agentCapabilities", {{"quota", json::object()}}}});
    limited.result({{"sessionId", "s"}});
    CHECK(limited.sent.back()["method"] == "quota/status");
    CHECK(limited.sent.back()["params"] == json::object());
    CHECK(limited.session.stage() == Stage::Ready);
    const json hours   = {{"label", "5h limit"}, {"usedPercent", 42}, {"resetsAt", "2026-10-06T18:00:00Z"}};
    const json week    = {{"label", "Weekly limit"}, {"usedPercent", 10.5}, {"resetsAt", "tomorrow"}};
    const json balance = {{"label", "Credits"}, {"used", 3}, {"remaining", 12}};
    const json month   = {{"label", "Monthly spend limit"}, {"used", 30}, {"limit", 40}};
    limited.result({{"pools", {{{"label", "Codex"}, {"meters", {hours, week}}}, {{"label", "Small"}, {"meters", {hours, balance, month}}}}}});
    const std::vector<ChatLimit>& limits = limited.session.usage().limits;
    REQUIRE(limits.size() == 4);
    CHECK(limits[0].name == "5h limit");
    CHECK(limits[0].left == 0.58f);
    CHECK(limits[0].resets == 1791309600);
    CHECK(limits[1].resets == 0);
    CHECK(limits[2].name == "Small 5h limit");
    CHECK(limits[3].name == "Monthly spend limit");
    CHECK(limits[3].left == 0.25f);

    // Each change has all of them.
    limited.hear({{"method", "quota/status_update"}, {"params", {{"pools", {{{"label", "Codex"}, {"meters", {week}}}}}}}});
    REQUIRE(limits.size() == 1);
    CHECK(limits[0].name == "Weekly limit");

    // One that does not know them now goes on without.
    Talk unknown;
    unknown.result({{"protocolVersion", 1}, {"agentCapabilities", {{"quota", json::object()}}}});
    unknown.result({{"sessionId", "s"}});
    unknown.error(-32603, "No network");
    CHECK(unknown.session.entries().empty());
    CHECK(unknown.session.stage() == Stage::Ready);
}

TEST("a moment is read as the agents write it, with parts of a second or without, and nothing else is one") {
    CHECK(momentOf("1970-01-02T00:00:01Z") == 86401);
    CHECK(momentOf("2026-10-06T18:00:00.250Z") == 1791309600);
    CHECK(momentOf("2026-10-06T18:00:00") == 0);
    CHECK(momentOf("2026-10-06") == 0);
    CHECK(momentOf("") == 0);
}

TEST("an agent that sends what is no message, or wants what the editor does not do, is still heard") {
    Talk talk;
    talk.begin();
    const size_t sent = talk.sent.size();
    for (const char* line : {"Loading...", "[]", "7", "{\"id\": 99, \"result\": 3}", "{\"method\": \"session/update\", \"params\": 4}"}) {
        talk.session.hear(line);
    }
    CHECK(talk.sent.size() == sent);
    talk.hear({{"id", "x"}, {"method", "fs/read_text_file"}, {"params", {{"path", "a"}}}});
    CHECK(talk.sent.back()["id"] == "x");
    CHECK(talk.sent.back()["error"]["code"] == -32601);
    talk.piece("Still here", "1");
    REQUIRE(talk.session.entries().size() == 1);

    // Without an id or a name, nothing can be drawn or picked.
    const json nameless = json::array({json::object(), {{"optionId", 1}, {"name", "Allow"}}, {{"optionId", "a"}}});
    talk.hear({{"id", 5}, {"method", "session/request_permission"}, {"params", {{"toolCall", {{"toolCallId", "w"}}}, {"options", nameless}}}});
    CHECK(!talk.session.question());
    CHECK(talk.sent.back()["error"]["code"] == -32602);
    const json values = json::array({json::object(), {{"value", "v"}}});
    talk.news({{"sessionUpdate", "config_option_update"}, {"configOptions", {{{"id", "model"}, {"options", values}}}}});
    CHECK(talk.session.choices().empty());
    talk.session.say("Go");
    talk.hear({{"id", talk.sent.back()["id"]}, {"error", "boom"}});
    CHECK(talk.session.entries().back().text.find("boom") != std::string::npos);
    CHECK(talk.session.stage() == Stage::Ready);

    Talk doorless;
    doorless.result({{"protocolVersion", 1}, {"authMethods", json::array({json::object()})}});
    CHECK(doorless.session.logins().empty());

    talk.session.end("Gone.");
    talk.piece("Not heard", "2");
    CHECK(talk.session.entries().back().text == "Gone.");
    CHECK(talk.session.entries().back().kind == Kind::Fault);
}

TEST("an agent's Markdown is read as headings, paragraphs, lists, quotes, code and tables, and a sign that opens nothing stays") {
    const std::vector<ChatBlock> blocks = chatBlocks(
        "## The plan\n"
        "Build *all* of the **yard** with `wall.cpp`,\nthen the gate.\n\n"
        "- walls\n"
        "  1. north\n"
        "\n"
        "```cpp\nint a = 2 * 3;\n\n  int b;\n```\n"
        "> Keep it\n> low.\n>\n> - and dry\n"
        "| a | b |\n|---|:-:|\n| 1 |\n| `x | y` | 2 \\| 3 | 4 |\n| - | - |\n"
        "2 * 3 is 6, and a_b stays"
    );
    REQUIRE(blocks.size() == 9);
    CHECK(blocks[0].kind == ChatBlock::Kind::Heading);
    CHECK(wordsIn(blocks[0]) == "The plan");
    CHECK(wordsIn(blocks[1]) == "Build all of the *yard* with `wall.cpp`,\nthen the gate.");
    CHECK(blocks[2].kind == ChatBlock::Kind::Item);
    CHECK(blocks[2].mark.empty());
    CHECK(wordsIn(blocks[3]) == "north");
    CHECK(blocks[3].depth == 1);
    CHECK(blocks[3].mark == "1.");
    CHECK(blocks[4].code == "int a = 2 * 3;\n\n  int b;");
    CHECK(blocks[5].kind == ChatBlock::Kind::Quote);
    CHECK(wordsIn(blocks[5]) == "Keep it\nlow.");
    CHECK(blocks[6].kind == ChatBlock::Kind::Item);
    // A row has as many cells as the heading, and all of its words.
    CHECK(blocks[7].kind == ChatBlock::Kind::Table);
    CHECK(wordsIn(blocks[7]) == "/<a><b>/<1><>/<`x | y`><2 | 3 | 4>/<-><->");
    CHECK(wordsIn(blocks[8]) == "2 * 3 is 6, and a_b stays");

    // While it is still written.
    CHECK(wordsIn(chatBlocks("so **bo").front()) == "so **bo");
    CHECK(wordsIn(chatBlocks("| a | b |").front()) == "| a | b |");
    CHECK(chatBlocks("```\nint a").front().code == "int a");
    CHECK(chatBlocks("").empty());
}

TEST("a link leads to the address on the web that it names, and any other address stays in sight") {
    const std::pair<const char*, const char*> rows[] = {
        {"[Words](https://a.b/c_(d)) here", "{Words|https://a.b/c_(d)} here"},
        {"[https://a.b](https://c.d)", "{https://a.b|https://c.d}"},
        {"<https://a.b> here", "{https://a.b|https://a.b} here"},
        {"See https://a.b/c, (https://a.b/c_(d)) or **http://a.b**.", "See {https://a.b/c|https://a.b/c}, ({https://a.b/c_(d)|https://a.b/c_(d)}) or {http://a.b|http://a.b}."},
        {"`https://a.b`", "`https://a.b`"},
        {"[Run](javascript:run()) or [open](file:///a)", "[Run](javascript:run()) or [open](file:///a)"},
        // A file of the project is known by its words.
        {"[the `wall`](src/wall.cpp:42) or [a wall](C:/game/wall.cpp)", "the `wall` or a wall"},
    };
    for (const auto& [written, shown] : rows) CHECK(wordsIn(chatBlocks(written).front()) == shown);
}
