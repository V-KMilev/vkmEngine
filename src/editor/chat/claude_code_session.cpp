#include "chat/claude_code_session.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "agent/json_rpc.h"
#include "agent/mcp_server.h"
#include "base/utf8.h"
#include "chat/chat_work.h"
#include "io/json/json_file.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using namespace JsonRpc;
using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Seconds = std::chrono::duration<float>;

// The events that are looked at by their names.
constexpr const char* START    = "SessionStart";
constexpr const char* QUESTION = "PermissionRequest";
constexpr const char* NOTICE   = "Notification";
constexpr const char* FAILURE  = "StopFailure";
constexpr const char* STOPPED  = "Interrupt";

// Tools of its own that are no work like the others.
constexpr const char* ASKS  = "AskUserQuestion";  ///< Asks the person something.
constexpr const char* PLANS = "ExitPlanMode";     ///< Shows a plan, and asks whether to begin.
constexpr const char* SEEKS = "ToolSearch";       ///< Loads another tool.

// The options of a question.
constexpr const char* ALLOW  = "allow";
constexpr const char* ALWAYS = "always";

constexpr const char* ALL_EDITS = "acceptEdits";  ///< Its mode in which it changes files without a question.

// The limits in its status, and what a person calls each.
constexpr std::pair<const char*, const char*> LIMITS[] = {{"five_hour", "5 hours"}, {"seven_day", "week"}, {"spend_limit", "budget"}};

constexpr const char* NOTHING = "{}";  ///< A hook's answer that decides nothing.

constexpr Seconds LONGEST_STILL{2};       ///< Until its terminal shows something new while it starts. It is still for longer only where it asks something.
constexpr Seconds LONGEST_RETURN{5};      ///< Until an event tells that it took what was typed.
constexpr Seconds LONGEST_COMMAND{0.5f};  ///< The same for a command, which can open a menu in the terminal. No event tells of that.
constexpr Seconds LONGEST_CHOICE{2};      ///< The same for a command that picks a model and the like. The status that tells of it comes a third of a second and the start of a program later, or it asks something first.
constexpr Seconds SHORTEST_QUIET{0.25f};  ///< After an event or a question, before something is typed. Until its hook has ended, the question is still open in the terminal.
constexpr Seconds SEND_EVERY{1};          ///< Until an event tells that the words are taken. A press that comes before them is lost, and one that comes after would send what the person was writing in the terminal.
constexpr Seconds STOP_AGAIN{1};          ///< Until an event tells that it stopped. A list of names that is open in the terminal takes the first press.

constexpr int LONGEST_HOOK = 24 * 60 * 60;  ///< In seconds. A person may come back to a question the next day, and the editor hears nothing while it opens a world.

// Keys, as a terminal sends them.
constexpr const char* PUT_ASIDE = "\x13";      ///< Ctrl+S. What the person was writing in the terminal comes back once the words are out.
constexpr const char* SEND      = "\x18\x13";  ///< Ctrl+X Ctrl+S, in one write. It sends what stands in the field, and chooses nothing in a question. Enter would say yes to a question that has just come up.
constexpr const char* STOP      = "\x03";      ///< Ctrl+C. Escape does another thing where the person has vim's keys.

constexpr size_t LONGEST_PASTE = 400;        ///< In bytes. Claude Code marks a long one as words that the person did not write.
constexpr size_t LONGEST_TEXT  = 64 * 1024;  ///< In bytes, of a text in an event, so that a frame can read it.

std::string keysFor(std::string words) {
    // One of these could end the paste, and what follows it would be keys.
    words.erase(std::remove_if(words.begin(), words.end(), [](unsigned char c) { return (c < ' ' && c != '\n' && c != '\t') || c == 0x7F; }), words.end());
    // An exclamation mark would run the words in a shell, and a backslash at the end would begin a new line.
    if (words.rfind('!', 0) == 0)               words.insert(0, " ");
    if (!words.empty() && words.back() == '\\') words += ' ';

    std::string keys = PUT_ASIDE;
    for (std::string_view rest = words; !rest.empty();) {
        const std::string_view line = rest.substr(0, rest.find('\n', 1));
        const size_t size = Utf8::fittingPrefix(line, LONGEST_PASTE);
        keys.append("\x1b[200~").append(rest.substr(0, size)).append("\x1b[201~");
        rest.remove_prefix(size);
    }
    return keys;
}

// As a path of the project, where @p path lies in its @p folder.
std::string within(const std::string& folder, const std::string& path) {
    const size_t end = folder.size();
    const bool inside = end > 0 && path.compare(0, end, folder) == 0 && (path[end] == '/' || path[end] == '\\');
    return inside ? path.substr(end + 1) : path;
}

// The tool, and what it works with. A command says it all.
std::string titleOf(const std::string& tool, const json& input, const std::string& folder) {
    if (std::string command = textIn(input, "command"); !command.empty()) return command;
    for (const char* key : {"file_path", "notebook_path", "pattern", "url", "query", "skill", "description"}) {
        if (const std::string what = textIn(input, key); !what.empty()) return tool + " " + within(folder, what);
    }
    return tool;
}

ChatEntry workIn(const json& event) {
    const std::string tool = textIn(event, "tool_name");
    const json& input = objectIn(event, "tool_input");
    ChatEntry work;
    work.kind  = Kind::Work;
    work.id    = textIn(event, "tool_use_id");
    // An agent of the person's own that they start has a type too.
    if (!textIn(event, "agent_id").empty()) work.by = textIn(event, "agent_type");
    work.state = State::Runs;
    nameWork(work, tool);
    if (work.tool.empty()) nameWork(work, titleOf(tool, input, textIn(event, "cwd")));
    if (tool == ASKS) {
        work.text = "It has a question";
    } else if (tool == PLANS) {
        work.text   = "Its plan";
        work.detail = textIn(input, "plan");
    } else if (tool == "Edit") {
        work.changes = changedLines(textIn(input, "file_path"), textIn(input, "old_string"), textIn(input, "new_string"));
    } else if (tool == "Write") {
        work.changes = changedLines(textIn(input, "file_path"), {}, textIn(input, "content"));
    } else {
        giveWork(work, input);
    }
    if (!work.by.empty()) work.text = work.by + ": " + work.text;
    return work;
}

// What came of a tool, where it is words.
std::string resultIn(const json& event) {
    const json& response = event.contains("tool_response") ? event["tool_response"] : event;
    std::string out;
    if (response.is_array()) {
        for (const json& content : response) addLine(out, textIn(content, "text"));
    }
    for (const char* key : {"stdout", "stderr", "error", "reason"}) {
        if (const std::string words = textIn(response, key); !words.empty()) addLine(out, words);
    }
    for (const auto& [asked, answer] : objectIn(response, "answers").items()) addLine(out, asked + " " + lineOf(answer));
    return out;
}

void shorten(json& part) {
    if (part.is_structured()) {
        for (json& inner : part) shorten(inner);
    } else if (part.is_string() && part.get_ref<const std::string&>().size() > LONGEST_TEXT) {
        part = "(too long to show here)";
    }
}

// What it may do from now on, a line each and in its own words, such as "Bash(npm test)".
std::string allowedBy(const json& suggestion) {
    std::string out;
    for (const json& rule : listIn(suggestion, "rules")) {
        const std::string name = textIn(rule, "toolName");
        const std::string ours = editorTool(name);
        const std::string with = textIn(rule, "ruleContent");
        addLine(out, (ours.empty() ? name : ours) + (with.empty() ? "" : "(" + with + ")"));
    }
    for (const json& folder : listIn(suggestion, "directories")) addLine(out, "Work in the folder " + (folder.is_string() ? folder.get<std::string>() : ""));
    if (textIn(suggestion, "mode") == ALL_EDITS)                 addLine(out, "Change each file in the project, also by commands such as cp, mv and rm");
    return out;
}

// The button names what it allows. An answer that holds more than we can name is not offered.
std::optional<ChatQuestion::Option> alwaysIn(const json& suggestions) {
    std::string allows;
    bool edits = false;
    for (const json& one : suggestions) {
        const std::string what = allowedBy(one);
        if (what.empty()) return std::nullopt;
        addLine(allows, what);
        edits |= textIn(one, "mode") == ALL_EDITS;
    }
    if (allows.empty()) return std::nullopt;
    const size_t line = allows.find('\n');
    const std::string first = allows.substr(0, line) + (line == std::string::npos ? "" : " and More");
    return ChatQuestion::Option{ALWAYS, edits ? "Allow All Edits" : "Always Allow " + first, "Until this conversation ends:\n" + allows, false};
}

// The value that a status gives for one of the choices, without a name where it has none.
ChatChoice::Value toldIn(const json& status, const std::string& choice) {
    if (choice == "model") return {textIn(objectIn(status, "model"), "id"), textIn(objectIn(status, "model"), "display_name"), {}};
    const std::string level = textIn(objectIn(status, choice.c_str()), "level");
    return {level, {}, {}};
}

// It tells "claude-opus-4-1" where the person picks "opus".
bool means(const ChatChoice::Value& offered, const std::string& told) {
    return offered.id == told || told.find("-" + offered.id + "-") != std::string::npos;
}

std::optional<float> leftIn(const json& status) {
    const std::optional<double> used = amountIn(status, "used_percentage");
    return used ? std::optional(leftOf(*used, 100.0)) : std::nullopt;
}

ChatUsage usageIn(const json& status) {
    ChatUsage usage;
    usage.memory = leftIn(objectIn(status, "context_window"));
    usage.cost   = moneyOf(amountIn(objectIn(status, "cost"), "total_cost_usd").value_or(0.0), "USD");
    for (const auto& [key, name] : LIMITS) {
        const json& limit = objectIn(objectIn(status, "rate_limits"), key);
        if (const std::optional<float> left = leftIn(limit)) usage.limits.push_back({name, *left, static_cast<int64_t>(amountIn(limit, "resets_at").value_or(0.0))});
    }
    return usage;
}

AgentAnswer waitFor(const std::shared_ptr<std::string>& reply) {
    if (!reply->empty()) return {*reply};
    return {{}, false, [reply](AgentCall&) { return waitFor(reply); }};
}

} // namespace

ClaudeCodeSession::ClaudeCodeSession(Type type, std::vector<ChatChoice> offers)
    : m_type(std::move(type))
    , m_offers(std::move(offers))
{
    talk().name = "Claude Code";
}

ClaudeCodeSession::~ClaudeCodeSession() {
    letGo();
}

const std::map<std::string, ClaudeCodeSession::Take>& ClaudeCodeSession::events() {
    static const std::map<std::string, Take> s_events = {
        {START,                &ClaudeCodeSession::started},
        {"UserPromptSubmit",   &ClaudeCodeSession::prompted},
        {"MessageDisplay",     &ClaudeCodeSession::wrote},
        {"PreToolUse",         &ClaudeCodeSession::begun},
        {"PostToolUse",        &ClaudeCodeSession::ended},
        {"PostToolUseFailure", &ClaudeCodeSession::ended},
        {"PermissionDenied",   &ClaudeCodeSession::ended},
        {NOTICE,               &ClaudeCodeSession::noticed},
        {"Stop",               &ClaudeCodeSession::finished},
        {FAILURE,              &ClaudeCodeSession::finished},
        {STOPPED,              &ClaudeCodeSession::finished},
    };
    return s_events;
}

json ClaudeCodeSession::settings(const std::string& program, uint16_t door) {
    const json hook = {{"type", "command"}, {"command", program}, {"args", {HOOK, std::to_string(door)}}, {"timeout", LONGEST_HOOK}};
    const json group = json::array({{{"hooks", json::array({hook})}}});
    json hooks = {{QUESTION, group}};
    for (const auto& [name, take] : events()) hooks[name] = group;

    // A shell runs this one. It finds the program by its name, as no spelling of a path with a space in it is read the same by all of them.
    const std::string status = std::filesystem::path(program).filename().string() + " " + HOOK + " " + std::to_string(door);

    json allowed = json::array();
    for (const AgentTool& tool : agentTools()) {
        if (tool.reads) allowed.push_back("mcp__" + std::string(McpServer::NAME) + "__" + tool.name);
    }
    return {
        {"hooks", std::move(hooks)},
        {"statusLine", {{"type", "command"}, {"command", status}}},
        {"permissions", {{"allow", std::move(allowed)}}},
    };
}

json ClaudeCodeSession::shortened(const std::string& event) {
    json whole = json::parse(event, nullptr, false);
    if (textIn(whole, "hook_event_name") != QUESTION) shorten(whole);
    return whole;
}

AgentAnswer ClaudeCodeSession::hear(const json& event) {
    if (stage() == Stage::Ended) return {};
    const std::string name = textIn(event, "hook_event_name");
    if (name.empty()) {
        readStatus(event);
        return {};
    }
    const std::string id = textIn(event, "session_id");
    // It begins another conversation at /clear and the like. A further one that starts up is another program's.
    if (name == START && (entries().empty() || textIn(event, "source") != "startup")) m_id = id;
    if (id != m_id) return {};

    // A helper goes on also while words are on their way, and while its terminal shows a menu.
    const bool own = textIn(event, "agent_id").empty();
    // One that is to stop can still be writing.
    if (own && stage() != Stage::Stopping) m_waited = Seconds(0);
    // A notice says nothing of whether a menu has gone.
    if (own && name != NOTICE) talk().elsewhere = Elsewhere::Nothing;
    if (name == QUESTION) return putQuestion(event);
    if (const auto known = events().find(name); known != events().end()) (this->*known->second)(event);
    return {};
}

void ClaudeCodeSession::update(Seconds passed, bool drew) {
    m_drew |= drew;
    const bool starts    = stage() == Stage::Connecting;
    const Seconds before = m_waited;
    m_waited = question() || (starts && (drew || !m_drew)) ? Seconds(0) : m_waited + passed;

    if (starts && m_waited >= LONGEST_STILL) {
        talk().elsewhere = Elsewhere::Other;
    } else if (stage() == Stage::Ready && talk().going > 0) {
        send(before);
    } else if (stage() == Stage::Ready && next() > 0 && !elsewhere() && m_waited >= SHORTEST_QUIET) {
        talk().going = next();
        m_waited = Seconds(0);
        m_type(keysFor(waiting(talk().going)));
    } else if (stage() == Stage::Stopping) {
        if (before < STOP_AGAIN && m_waited >= STOP_AGAIN) m_type(STOP);
        if (m_waited >= LONGEST_RETURN)                    leaveToTerminal(Elsewhere::Other);
    }
}

void ClaudeCodeSession::readStatus(const json& status) {
    talk().usage = usageIn(status);
    std::vector<ChatChoice> choices;
    bool changed = false;
    for (ChatChoice choice : m_offers) {
        ChatChoice::Value told = toldIn(status, choice.id);
        // Such as the effort of a model that knows none.
        if (told.id.empty()) continue;
        auto current = std::find_if(choice.values.begin(), choice.values.end(), [&told](const ChatChoice::Value& offered) { return means(offered, told.id); });
        if (current == choice.values.end()) current = choice.values.insert(current, {told.id, told.id, {}});
        if (!told.name.empty())             current->name = std::move(told.name);
        choice.current = current->id;
        changed |= std::any_of(talk().choices.begin(), talk().choices.end(), [&choice](const ChatChoice& last) { return last.id == choice.id && last.current != choice.current; });
        choices.push_back(std::move(choice));
    }
    talk().choices = std::move(choices);
    if (changed && talk().going > 0 && isChoice(talk().waiting.front())) arrived();
    // It tells this once more when a menu has gone, also where the person changed nothing in it.
    if (inMenu()) talk().elsewhere = Elsewhere::Nothing;
}

bool ClaudeCodeSession::isChoice(const std::string& text) const {
    return std::any_of(choices().begin(), choices().end(), [&text](const ChatChoice& choice) { return text.rfind("/" + choice.id + " ", 0) == 0; });
}

void ClaudeCodeSession::choose(const std::string& id, const std::string& value) {
    const std::string name = "/" + id + " ";
    const auto& waits = talk().waiting;
    const auto last  = std::find_if(waits.rbegin(), waits.rend(), [&name](const std::string& text) { return text.rfind(name, 0) == 0; });
    const auto shown = std::find_if(choices().begin(), choices().end(), [&id](const ChatChoice& choice) { return choice.id == id; });
    // One that changes nothing is not typed, as no status would tell of it.
    if ((last == waits.rend() ? name + shown->current : *last) != name + value) say(name + value);
}

void ClaudeCodeSession::send(Seconds before) {
    const std::string& first = talk().waiting.front();
    const bool command = isCommand(first);
    if (m_waited < (isChoice(first) ? LONGEST_CHOICE : command ? LONGEST_COMMAND : LONGEST_RETURN)) {
        const bool due = std::ceil(m_waited / SEND_EVERY) > std::ceil(before / SEND_EVERY);
        // No event tells that a command is taken, after which one more press would send what the person was writing in the terminal.
        if (due && (!command || before == Seconds(0))) m_type(SEND);
        return;
    }
    if (command) arrived();
    leaveToTerminal(command ? Elsewhere::Menu : Elsewhere::Other);
}

void ClaudeCodeSession::leaveToTerminal(Elsewhere what) {
    talk().going     = 0;
    talk().stage     = Stage::Ready;
    talk().elsewhere = what;
}

void ClaudeCodeSession::end(const std::string& why) {
    // Where it has not begun, its terminal alone says what is wrong.
    if (stage() == Stage::Connecting) talk().elsewhere = Elsewhere::Other;
    ChatSession::end(why);
    letGo();
}

// The person is back in the chat. update() types the words, as soon as no question can take them.
void ClaudeCodeSession::prompt() { talk().elsewhere = Elsewhere::Nothing; }

void ClaudeCodeSession::arrived() { withdraw(talk().going); }

void ClaudeCodeSession::cancel() {
    if (stage() == Stage::Answering) {
        talk().stage = Stage::Stopping;
        m_waited = Seconds(0);
        // Nothing is typed while a question is open. The no to one of its own stops it, and update() stops it where only a helper asked.
        if (!question()) m_type(STOP);
    }
    while (question()) refuse();
}

void ClaudeCodeSession::started(const json& event) {
    // Such as /clear, of which no other event tells.
    arrived();
    const std::string source = textIn(event, "source");
    if (source == "compact") {
        add(Kind::Note, "It summed up what was said so far, to have room for more.");
        return;
    }
    if (source == "clear")  talk().entries.clear();
    if (source == "resume") add(Kind::Note, "It goes on with an earlier conversation, which stands in its terminal.");
    settle();
    becomeReady();
}

void ClaudeCodeSession::prompted(const json& event) {
    talk().stage = Stage::Answering;
    const std::string words = textIn(event, "prompt");
    // With these words it tells itself that a helper is done.
    if (words.rfind("<task-notification>", 0) == 0) return;
    add(Kind::Person, words);
    arrived();
}

void ClaudeCodeSession::wrote(const json& event) {
    const std::string id = textIn(event, "message_id");
    ChatEntry* message   = find(Kind::Agent, id);
    if (!message) message = &add(Kind::Agent, {}, id);
    message->text += textIn(event, "delta");
}

void ClaudeCodeSession::begun(const json& event) {
    // It can go on by itself after it has stopped, as with a goal. The start of a tool that comes late, after the person has stopped it, is none of that.
    const bool goesOn = textIn(event, "agent_id").empty() && textIn(event, "prompt_id") != m_stopped;
    if (goesOn && stage() == Stage::Ready)   talk().stage = Stage::Answering;
    if (textIn(event, "tool_name") != SEEKS) talk().entries.push_back(workIn(event));
}

void ClaudeCodeSession::ended(const json& event) {
    ChatEntry* work = find(Kind::Work, textIn(event, "tool_use_id"));
    if (!work) return;
    work->state = event.contains("tool_response") ? State::Done : State::Failed;
    if (std::string result = resultIn(event); !result.empty()) work->detail = std::move(result);
    // The person has answered in the terminal.
    close(work->id, NOTHING);
}

void ClaudeCodeSession::noticed(const json& event) {
    const std::string what = textIn(event, "notification_type");
    if (!question() && (what == "permission_prompt" || what == "elicitation_dialog")) talk().elsewhere = Elsewhere::Other;
}

void ClaudeCodeSession::finished(const json& event) {
    const std::string how = textIn(event, "hook_event_name");
    m_waited = Seconds(0);
    settle();
    if (how == STOPPED) {
        add(Kind::Note, "Stopped.");
        m_stopped = textIn(event, "prompt_id");
    }
    if (how == FAILURE) {
        const std::string words = textIn(event, "last_assistant_message");
        add(Kind::Fault, words.empty() ? "It gave up: " + textIn(event, "error") : words);
    }
    becomeReady();
    // It asks there what to do at a limit that is used up.
    if (how == FAILURE && textIn(event, "error") == "rate_limit") talk().elsewhere = Elsewhere::Other;
}

AgentAnswer ClaudeCodeSession::putQuestion(const json& event) {
    ChatEntry asks = workIn(event);
    // It does not say which work it is about, of which the chat has only the shortened words.
    json brief = event;
    shorten(brief);
    const ChatEntry known = workIn(brief);
    auto& entries = talk().entries;
    auto work = std::find_if(entries.rbegin(), entries.rend(), [&](const ChatEntry& entry) {
        return entry.state == State::Runs && entry.text == known.text && entry.given == known.given && entry.changes == known.changes && !m_asked.count(entry.id);
    });
    if (work == entries.rend()) {
        entries.push_back(asks);
        work     = entries.rbegin();
        work->id = "asked " + std::to_string(entries.size());
    }
    // The person sees all of what they are asked about.
    work->given   = std::move(asks.given);
    work->changes = std::move(asks.changes);
    const auto reply = std::make_shared<std::string>();
    m_asked[work->id] = {lineOf(event), reply, {}};

    auto& questions = talk().questions;
    for (const json& one : listIn(objectIn(event, "tool_input"), "questions")) {
        const std::string words = textIn(one, "question");
        const bool several = one.contains("multiSelect") && one["multiSelect"] == true;
        ChatQuestion& question = questions.emplace_back(ChatQuestion{work->id + words, work->id, words, {}, several});
        for (const json& option : listIn(one, "options")) {
            const std::string label = textIn(option, "label");
            question.options.push_back({label, label, textIn(option, "description"), false});
        }
    }
    if (textIn(event, "tool_name") != ASKS) {
        ChatQuestion& question = questions.emplace_back(ChatQuestion{work->id, work->id, {}, {{ALLOW, "Allow", {}, true}}});
        if (std::optional<ChatQuestion::Option> always = alwaysIn(listIn(event, "permission_suggestions"))) question.options.push_back(std::move(*always));
    }
    // It was on its way when the person pressed Stop.
    if (stage() == Stage::Stopping && question()) refuse();
    return waitFor(reply);
}

void ClaudeCodeSession::answer(const std::string& id) {
    if (!question()) return;
    const ChatQuestion answered = *question();
    Asked& asked = m_asked[answered.work];
    json event = parseJson(asked.event);
    json& input = event["tool_input"];
    json decision = {{"behavior", "allow"}};
    if (!answered.words.empty()) {
        asked.answers[answered.words] = id;
        if (asked.answers.size() < listIn(input, "questions").size()) {
            talk().questions.erase(talk().questions.begin());
            return;
        }
        input["answers"] = asked.answers;
    } else if (id == ALWAYS) {
        json rules = listIn(event, "permission_suggestions");
        // A rule would else be written into a file of the project.
        for (json& rule : rules) rule["destination"] = "session";
        decision["updatedPermissions"] = std::move(rules);
    }
    // It takes the answer to these two only with what they were given.
    if (const std::string tool = textIn(event, "tool_name"); tool == ASKS || tool == PLANS) decision["updatedInput"] = std::move(input);
    decide(answered.work, std::move(decision));
}

void ClaudeCodeSession::leave(const ChatQuestion& question) { close(question.work, NOTHING); }

void ClaudeCodeSession::refuse() {
    const std::string work = question()->work;
    // No event tells of the step of a helper that it is not done.
    find(Kind::Work, work)->state = State::Stopped;
    // It stops, and does what the person says next. Without the interrupt it would look for a way of its own.
    decide(work, {{"behavior", "deny"}, {"interrupt", true}});
}

void ClaudeCodeSession::decide(const std::string& work, json decision) {
    const bool heard = close(work, lineOf({{"hookSpecificOutput", {{"hookEventName", QUESTION}, {"decision", std::move(decision)}}}}));
    // Without its hook the question is open in the terminal alone.
    talk().elsewhere = heard ? Elsewhere::Nothing : Elsewhere::Other;
}

void ClaudeCodeSession::letGo() {
    while (!m_asked.empty()) close(m_asked.begin()->first, NOTHING);
}

bool ClaudeCodeSession::close(const std::string& work, const std::string& reply) {
    const auto asked = m_asked.find(work);
    if (asked == m_asked.end()) return false;
    const auto hook = asked->second.reply.lock();
    if (hook) *hook = reply;
    auto& questions = talk().questions;
    questions.erase(std::remove_if(questions.begin(), questions.end(), [&](const ChatQuestion& question) { return question.work == asked->first; }), questions.end());
    m_asked.erase(asked);
    return hook != nullptr;
}

} // namespace Vkm::Engine
