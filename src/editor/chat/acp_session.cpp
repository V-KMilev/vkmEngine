#define VKM_LOG_CATEGORY "CHAT"

#include "chat/acp_session.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "agent/json_rpc.h"
#include "chat/chat_work.h"
#include "io/json/json_file.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using namespace JsonRpc;
using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Step  = ChatStep::State;

constexpr int VERSION       = 1;       ///< Of the protocol.
constexpr int LOGIN_MISSING = -32000;  ///< The protocol's own error.

constexpr const char* INITIALIZE   = "initialize";
constexpr const char* AUTHENTICATE = "authenticate";
constexpr const char* NEW          = "session/new";
constexpr const char* PROMPT       = "session/prompt";
constexpr const char* CANCEL       = "session/cancel";
constexpr const char* CHOOSE       = "session/set_config_option";
constexpr const char* LIMITS       = "quota/status";
constexpr const char* NEW_LIMITS   = "quota/status_update";
constexpr const char* UPDATE       = "session/update";
constexpr const char* MAY_I        = "session/request_permission";

constexpr const char* ALLOW_ONCE = "allow_once";

// A choice as an agent has it that does not know the protocol's general form of one yet.
struct OlderChoice {
    const char* name;
    const char* key;      ///< Of the object that has it.
    const char* values;   ///< The key of its values there,
    const char* id;       ///< and that of the id of each.
    const char* current;  ///< The key of the id that counts.
    const char* method;   ///< Picks one. It is ChatChoice::id too.
    const char* picked;   ///< What that method calls the id.
};

constexpr OlderChoice MODEL{"Model", "models", "availableModels", "modelId", "currentModelId", "session/set_model", "modelId"};
constexpr OlderChoice MODE{"Mode", "modes", "availableModes", "id", "currentModeId", "session/set_mode", "modeId"};

constexpr const char* NO_LOGIN = "It needs a key or a login that the editor cannot give it. What it takes stands below.";

std::string textOf(const json& content) {
    const std::string type = textIn(content, "type");
    if (type == "text")          return textIn(content, "text");
    if (type == "resource_link") return textIn(content, "uri");
    return type.empty() ? "" : "(" + type + ")";
}

// What a tool is given. Some agents wrap it, beside the names of a server and its tool that make the title.
const json& inputIn(const json& update) {
    const json& input  = objectIn(update, "rawInput");
    const bool wrapped = textIn(update, "title") == textIn(input, "server") + ": " + textIn(input, "tool");
    return wrapped ? objectIn(input, "arguments") : input;
}

// What came of a tool, where an agent gives that as the tool server sent it and in no other way: its words, or why it failed.
std::string answerIn(const json& output) {
    std::string words;
    for (const json& content : listIn(objectIn(output, "result"), "content")) addLine(words, textOf(content));
    return words.empty() ? textIn(objectIn(output, "error"), "message") : words;
}

State stateOf(const std::string& status) {
    if (status == "completed") return State::Done;
    if (status == "failed")    return State::Failed;
    return State::Runs;
}

// Why an agent ended its answer before it was done. Empty when it was.
std::string endedEarly(const std::string& reason) {
    if (reason == "cancelled")         return "Stopped.";
    if (reason == "max_tokens")        return "It stopped because its answer grew too long. Tell it to go on.";
    if (reason == "max_turn_requests") return "It stopped because it took too many steps. Tell it to go on.";
    if (reason == "refusal")           return "It refuses to go on with this.";
    return {};
}

std::string whyIn(const json& error) {
    const std::string why  = textIn(error, "message");
    const std::string more = textIn(objectIn(error, "data"), "details");
    if (why.empty()) return "It gave an error: " + lineOf(error);
    return why + (more.empty() ? "" : ": " + more);
}

} // namespace

AcpSession::AcpSession(ChatPlace place, Send send)
    : m_place(std::move(place))
    , m_send(std::move(send))
{
    request(INITIALIZE, {
        {"protocolVersion", VERSION},
        {"clientInfo", {{"name", VKM_ENGINE_NAME}, {"version", VKM_ENGINE_VERSION}}},
        // The agent reads and writes the project's files with hands of its own.
        {"clientCapabilities", {{"fs", {{"readTextFile", false}, {"writeTextFile", false}}}, {"terminal", false}}},
    });
}

void AcpSession::hear(const std::string& line) {
    if (talk().stage == Stage::Ended) return;
    json message;
    try {
        message = parseJson(line);
    } catch (const json::exception&) {
        LOG_WARNING("An agent wrote what is no message: %.200s", line.c_str());
        return;
    }
    const std::string method = textIn(message, "method");
    if (method.empty())              answered(message);
    else if (message.contains("id")) requested(method, message["id"], objectIn(message, "params"));
    else if (method == UPDATE)       informed(objectIn(objectIn(message, "params"), "update"));
    else if (method == NEW_LIMITS)   readLimits(objectIn(message, "params"));
}

void AcpSession::answer(const std::string& id) {
    if (!question()) return;
    m_send(resultLine(parseJson(question()->request), {{"outcome", {{"outcome", "selected"}, {"optionId", id}}}}));
    talk().questions.erase(talk().questions.begin());
}

void AcpSession::cancel() {
    if (talk().stage != Stage::Answering) return;
    talk().stage = Stage::Stopping;
    m_send(requestLine(CANCEL, {{"sessionId", m_id}}, 0));
    dropQuestions();
}

void AcpSession::login(const std::string& id) {
    if (talk().stage != Stage::Login) return;
    talk().stage = Stage::LoggingIn;
    request(AUTHENTICATE, {{"methodId", id}});
}

void AcpSession::choose(const std::string& id, const std::string& value) {
    if (m_id.empty() || talk().stage == Stage::Ended) return;
    for (const OlderChoice& older : {MODEL, MODE}) {
        if (id != older.method) continue;
        request(id, {{"sessionId", m_id}, {older.picked, value}}, value);
        return;
    }
    request(CHOOSE, {{"sessionId", m_id}, {"configId", id}, {"value", value}});
}

void AcpSession::prompt() {
    const std::string text = withdraw(next());
    add(Kind::Person, text);
    send(text);
}

void AcpSession::leave(const ChatQuestion& question) {
    m_send(resultLine(parseJson(question.request), {{"outcome", {{"outcome", "cancelled"}}}}));
}

void AcpSession::request(const std::string& method, json params, const std::string& value) {
    m_unanswered[++m_requests] = {method, value};
    m_send(requestLine(method, std::move(params), m_requests));
}

void AcpSession::open() {
    const json tools = {{"name", McpServer::NAME}, {"command", m_place.tools.command}, {"args", m_place.tools.args}, {"env", json::array()}};
    request(NEW, {{"cwd", m_place.folder}, {"mcpServers", json::array({tools})}});
}

void AcpSession::send(const std::string& text) {
    talk().stage = Stage::Answering;
    request(PROMPT, {{"sessionId", m_id}, {"prompt", json::array({{{"type", "text"}, {"text", text}}})}});
}

void AcpSession::answered(const json& message) {
    const auto asked = m_unanswered.find(numberIn(message, "id"));
    if (asked == m_unanswered.end()) return;
    const auto [method, value] = asked->second;
    m_unanswered.erase(asked);

    const json& result = objectIn(message, "result");
    if (message.contains("error"))   refused(method, message["error"]);
    else if (method == INITIALIZE)   greeted(result);
    else if (method == AUTHENTICATE) loggedIn();
    else if (method == NEW)          opened(result);
    else if (method == PROMPT)       finished(textIn(result, "stopReason"));
    else if (method == CHOOSE)       readChoices(result);
    else if (method == LIMITS)       readLimits(result);
    else if (!value.empty())         count(method, value);
}

void AcpSession::requested(const std::string& method, const json& id, const json& params) {
    if (method != MAY_I) {
        m_send(errorLine(id, {{"code", NO_METHOD}, {"message", "this editor does not do '" + method + "'"}}));
        return;
    }
    const json& call = objectIn(params, "toolCall");
    follow(call);
    ChatQuestion question{lineOf(id), textIn(call, "toolCallId"), {}, {}};
    for (const json& option : listIn(params, "options")) {
        ChatQuestion::Option read{textIn(option, "optionId"), textIn(option, "name"), {}, textIn(option, "kind") == ALLOW_ONCE};
        if (!read.id.empty() && !read.name.empty()) question.options.push_back(std::move(read));
    }
    if (question.options.empty()) {
        m_send(errorLine(id, {{"code", WRONG_PARAMS}, {"message", "a question needs options, each with an optionId and a name"}}));
        return;
    }
    talk().questions.push_back(std::move(question));
    // It was on its way when the person pressed Stop.
    if (talk().stage == Stage::Stopping) dropQuestions();
}

void AcpSession::informed(const json& update) {
    const std::string kind = textIn(update, "sessionUpdate");
    if (kind == "agent_message_chunk")                          write(textOf(objectIn(update, "content")), textIn(update, "messageId"));
    else if (kind == "tool_call" || kind == "tool_call_update") follow(update);
    else if (kind == "plan")                                    readPlan(update);
    else if (kind == "config_option_update")                    readChoices(update);
    else if (kind == "current_mode_update")                     count(MODE.method, textIn(update, MODE.current));
    else if (kind == "usage_update")                            readUsage(update);
}

void AcpSession::greeted(const json& result) {
    if (const int version = numberIn(result, "protocolVersion"); version != VERSION) {
        end("It speaks version " + std::to_string(version) + " of the protocol, and this editor speaks version " + std::to_string(VERSION) + ".");
        return;
    }
    const json& info = objectIn(result, "agentInfo");
    const std::string title = textIn(info, "title");
    talk().name   = title.empty() ? textIn(info, "name") : title;
    m_tellsLimits = objectIn(result, "agentCapabilities").contains("quota");
    for (const json& method : listIn(result, "authMethods")) {
        // One of the type "terminal" is for a program that has a terminal to show.
        if (const std::string type = textIn(method, "type"); !type.empty() && type != "agent") continue;
        ChatLogin login{textIn(method, "id"), textIn(method, "name"), textIn(method, "description")};
        if (!login.id.empty() && !login.name.empty()) talk().logins.push_back(std::move(login));
    }
    open();
}

void AcpSession::loggedIn() {
    if (m_id.empty()) {
        talk().stage = Stage::Connecting;
        open();
        return;
    }
    // It wanted the login in the middle of the conversation, and did not take the last words.
    const auto last = std::find_if(talk().entries.rbegin(), talk().entries.rend(), [](const ChatEntry& entry) { return entry.kind == Kind::Person; });
    send(last->text);
}

void AcpSession::opened(const json& result) {
    m_id = textIn(result, "sessionId");
    if (m_id.empty()) {
        end("It did not say which conversation it began, so nothing can be said in it.");
        return;
    }
    if (result.contains("configOptions")) readChoices(result);
    else                                  readOlderChoices(result);
    if (m_tellsLimits)                    request(LIMITS, json::object());
    becomeReady();
}

void AcpSession::finished(const std::string& reason) {
    settle();
    if (const std::string why = endedEarly(reason); !why.empty()) add(Kind::Note, why);
    becomeReady();
}

void AcpSession::refused(const std::string& method, const json& error) {
    if (talk().stage == Stage::Stopping && method == PROMPT) {
        finished("cancelled");
        return;
    }
    const std::string why = whyIn(error);
    if (method == LIMITS) {
        LOG_WARNING("The agent does not say what is left of its limits: %s", why.c_str());
        return;
    }
    const bool login = numberIn(error, "code") == LOGIN_MISSING;
    if (login && !talk().logins.empty() && (method == NEW || method == PROMPT)) {
        settle();
        add(Kind::Note, why);
        talk().stage = Stage::Login;
        return;
    }
    if (method == INITIALIZE || method == NEW) {
        end(login ? why + "\n" + NO_LOGIN : why);
        return;
    }
    add(Kind::Fault, why);
    if (method == AUTHENTICATE) talk().stage = Stage::Login;
    if (method == PROMPT)       finished({});
}

void AcpSession::write(const std::string& text, const std::string& id) {
    const bool goesOn = !talk().entries.empty() && talk().entries.back().kind == Kind::Agent && talk().entries.back().id == id;
    ChatEntry& entry  = goesOn ? talk().entries.back() : add(Kind::Agent, {}, id);
    entry.text += text;
}

void AcpSession::follow(const json& update) {
    const std::string id = textIn(update, "toolCallId");
    ChatEntry* entry     = find(Kind::Work, id);
    if (!entry) {
        entry        = &add(Kind::Work, {}, id);
        entry->state = State::Runs;
    }
    const std::string title  = textIn(update, "title");
    const std::string status = textIn(update, "status");
    nameWork(*entry, title);
    giveWork(*entry, inputIn(update));
    // Agents call a command by all of its lines, and not each of them gives those as arguments too.
    if (entry->given.empty() && title.find('\n') != std::string::npos) entry->given = title;
    if (!status.empty())                                               entry->state = stateOf(status);

    std::string changes;
    std::string detail;
    for (const json& content : listIn(update, "content")) {
        const std::string type = textIn(content, "type");
        if (type == "diff")    addLine(changes, changedLines(textIn(content, "path"), textIn(content, "oldText"), textIn(content, "newText")));
        if (type == "content") addLine(detail, textOf(objectIn(content, "content")));
    }
    if (detail.empty()) detail = answerIn(objectIn(update, "rawOutput"));
    if (!changes.empty())                        entry->changes = std::move(changes);
    // Some agents say here once more what the work is for.
    if (!detail.empty() && detail != entry->why) entry->detail  = std::move(detail);
}

void AcpSession::readPlan(const json& update) {
    std::vector<ChatStep> steps;
    for (const json& said : listIn(update, "entries")) {
        const std::string status = textIn(said, "status");
        ChatStep step{textIn(said, "content"), status == "completed" ? Step::Done : status == "in_progress" ? Step::Now : Step::Ahead};
        if (!step.text.empty()) steps.push_back(std::move(step));
    }
    const auto newest = std::find_if(talk().entries.rbegin(), talk().entries.rend(), [](const ChatEntry& entry) {
        return entry.kind == Kind::Plan || entry.kind == Kind::Person;
    });
    const bool goesOn = newest != talk().entries.rend() && newest->kind == Kind::Plan;
    if (goesOn)              newest->steps = std::move(steps);
    else if (!steps.empty()) add(Kind::Plan, {}).steps = std::move(steps);
}

void AcpSession::readChoices(const json& from) {
    if (!from.contains("configOptions")) return;
    talk().choices.clear();
    for (const json& option : listIn(from, "configOptions")) {
        ChatChoice choice{textIn(option, "id"), textIn(option, "name"), textIn(option, "description"), textIn(option, "currentValue"), {}};
        const auto add = [&choice](const json& said) {
            ChatChoice::Value value{textIn(said, "value"), textIn(said, "name"), textIn(said, "description")};
            if (!value.id.empty() && !value.name.empty()) choice.values.push_back(std::move(value));
        };
        for (const json& value : listIn(option, "options")) {
            // A group has values of its own.
            if (value.is_object() && value.contains("options")) std::for_each(value["options"].begin(), value["options"].end(), add);
            else                                                add(value);
        }
        if (!choice.id.empty() && !choice.values.empty()) talk().choices.push_back(std::move(choice));
    }
}

void AcpSession::readOlderChoices(const json& from) {
    for (const OlderChoice& older : {MODEL, MODE}) {
        const json& has = objectIn(from, older.key);
        ChatChoice choice{older.method, older.name, {}, textIn(has, older.current), {}};
        for (const json& said : listIn(has, older.values)) {
            ChatChoice::Value value{textIn(said, older.id), textIn(said, "name"), textIn(said, "description")};
            if (!value.id.empty() && !value.name.empty()) choice.values.push_back(std::move(value));
        }
        if (!choice.values.empty()) talk().choices.push_back(std::move(choice));
    }
}

void AcpSession::count(const std::string& id, const std::string& value) {
    for (ChatChoice& choice : talk().choices) {
        if (choice.id == id) choice.current = value;
    }
}

void AcpSession::readUsage(const json& update) {
    const double whole = amountIn(update, "size").value_or(0.0);
    const json& cost   = objectIn(update, "cost");
    if (whole > 0.0)                                                   talk().usage.memory = leftOf(amountIn(update, "used").value_or(0.0), whole);
    if (const std::optional<double> amount = amountIn(cost, "amount")) talk().usage.cost   = moneyOf(*amount, textIn(cost, "currency"));
}

void AcpSession::readLimits(const json& from) {
    std::vector<ChatLimit>& limits = talk().usage.limits;
    limits.clear();
    for (const json& pool : listIn(from, "pools")) {
        for (const json& meter : listIn(pool, "meters")) {
            const std::optional<double> percent = amountIn(meter, "usedPercent");
            const std::optional<double> used    = percent ? percent : amountIn(meter, "used");
            const double whole = percent ? 100.0 : amountIn(meter, "limit").value_or(0.0);
            const std::string name = textIn(meter, "label");
            // A mere amount, such as that of credits, is no part of a whole.
            if (!used || whole <= 0.0 || name.empty()) continue;
            // Two pools can have a limit of the same length.
            const bool twice = std::any_of(limits.begin(), limits.end(), [&name](const ChatLimit& limit) { return limit.name == name; });
            limits.push_back({(twice ? textIn(pool, "label") + " " : "") + name, leftOf(*used, whole), momentOf(textIn(meter, "resetsAt"))});
        }
    }
}

} // namespace Vkm::Engine
