#include "panels/chat_panel.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include "chat/chat.h"
#include "chat/chat_session.h"
#include "editor_state.h"
#include "panels/chat_blocks.h"
#include "terminal/terminal.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

using Kind  = ChatEntry::Kind;
using Stage = ChatSession::Stage;

// In design pixels.
constexpr float MOST_DETAIL   = 220.0f;  ///< The height of what a tool is given, changes and says. What is longer scrolls.
constexpr float MOST_CHOICE   = 160.0f;  ///< The width of a combo with a choice. It is as wide as what is chosen otherwise.
constexpr float LEAST_BESIDE  = 140.0f;  ///< The width that a text or a field has at least beside a button. With less it has a line of its own.

constexpr float MOST_ASKED    = 0.25f;  ///< The height of each of the two boxes that say what it asks leave for, of the window's height, so that the answers stay in sight.
constexpr float OTHER_ROWS    = 6.0f;   ///< What the window has room for beside a question in words and its options: the row at the top, a line of the talk, the label, two rows for the answer, and what is between them.
constexpr float ICON_SHARE    = 0.3f;   ///< Half an icon's size, of the row's height.
constexpr float FIELD_LINES   = 3.0f;   ///< Of text, in the field for the person's words.
constexpr float DOTS_A_SECOND = 3.0f;   ///< Behind "Working", while the agent is at it.

constexpr float LITTLE_LEFT = 0.1f;  ///< Of a limit. From there on it stands out.

constexpr double UNREAD = 0.5;  ///< Seconds in which nobody has read a new question yet, so that a click was meant for what stood in its place before.

constexpr const char* WHAT_IT_DOES =
    "It works in this project beside you: it changes files and the scene, builds, plays and looks at the game. "
    "What it does to the scene, you undo as your own.";

constexpr const char* LETS_IN = "Also turns on Let Agents In (Preferences > AI Agents).";

// As beginBox, but what is higher than @p most scrolls.
void beginShortBox(const char* id, float most, ImGuiWindowFlags flags = ImGuiWindowFlags_None) {
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, most));
    beginBox(id, EditorStyle::FIELD, flags);
}

const ImVec4& inkOf(std::string_view changed) {
    if (changed.substr(0, 2) == "+ ") return EditorStyle::SUCCESS;
    if (changed.substr(0, 2) == "- ") return EditorStyle::DANGER;
    return EditorStyle::TEXT_SECONDARY;
}

// The lines that come and go in a file have colors, which @p changes says.
void drawLines(const char* id, const std::vector<std::string_view>& lines, bool changes, float most) {
    if (lines.empty()) return;
    EditorStyle::pushCodeFont();
    // Only the lines in sight are drawn. In this font the longest is the widest.
    const std::string_view longest = *std::max_element(lines.begin(), lines.end(), [](std::string_view a, std::string_view b) { return a.size() < b.size(); });
    ImGui::SetNextWindowContentSize(ImVec2(ImGui::CalcTextSize(longest.data(), longest.data() + longest.size()).x, 0.0f));
    beginShortBox(id, most, ImGuiWindowFlags_HorizontalScrollbar);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(lines.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const std::string_view line = lines[static_cast<size_t>(i)];
            ImGui::PushStyleColor(ImGuiCol_Text, changes ? inkOf(line) : EditorStyle::TEXT);
            ImGui::TextUnformatted(line.data(), line.data() + line.size());
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
    ImGui::PopFont();
}

// What the work is done with. Of a change to a file that is the change.
void drawGiven(const ChatEntry& work, float most) {
    if (!work.changes.empty()) {
        drawLines("##given", linesOf(work.changes), true, most);
        return;
    }
    if (work.given.empty()) return;
    // The person may be asked about it, so no end of a long command is out of sight.
    EditorStyle::pushCodeFont();
    beginShortBox("##given", most);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(work.given.data(), work.given.data() + work.given.size());
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopFont();
}

struct WorkSign {
    EditorIcon  icon;
    ImVec4      ink;
    const char* tip;
};

WorkSign signOf(ChatEntry::State state) {
    switch (state) {
        case ChatEntry::State::Runs:    return {EditorIcon::Ellipsis, EditorStyle::ACCENT, "It is at this now"};
        case ChatEntry::State::Failed:  return {EditorIcon::Error, EditorStyle::DANGER, "It did not work"};
        case ChatEntry::State::Stopped: return {EditorIcon::Cross, EditorStyle::TEXT_SECONDARY, "It was stopped"};
        case ChatEntry::State::Done:    break;
    }
    return {EditorIcon::Check, EditorStyle::SUCCESS, "Done"};
}

// A step that was begun looks as other work does.
WorkSign signOf(ChatStep::State state) {
    if (state == ChatStep::State::Ahead) return {EditorIcon::Empty, EditorStyle::TEXT_SECONDARY, "It comes later"};
    return signOf(state == ChatStep::State::Now ? ChatEntry::State::Runs : ChatEntry::State::Done);
}

void drawPlan(const std::vector<ChatStep>& steps) {
    for (const ChatStep& step : steps) {
        const WorkSign sign = signOf(step.state);
        inlineIcon(sign.icon, ImGui::GetTextLineHeight(), ImGui::GetColorU32(sign.ink));
        itemTip("%s", sign.tip);
        ImGui::SameLine(0.0f, EditorStyle::px(EditorStyle::TIGHT));
        ImGui::PushStyleColor(ImGuiCol_Text, step.state == ChatStep::State::Now ? EditorStyle::TEXT : EditorStyle::TEXT_SECONDARY);
        ImGui::TextWrapped("%s", step.text.c_str());
        ImGui::PopStyleColor();
    }
}

// Of all words that decide how high the entry is. The states of a plan's steps change its colors alone.
size_t lengthOf(const ChatEntry& entry) {
    size_t length = entry.text.size() + entry.why.size() + entry.given.size() + entry.changes.size() + entry.detail.size();
    for (const ChatStep& step : entry.steps) length += step.text.size();
    return length;
}

void drawCopyMenu(const ChatEntry& entry) {
    const bool pointed = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
        && ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (pointed && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("##copy");
    if (!ImGui::BeginPopup("##copy")) return;
    if (ImGui::MenuItem("Copy")) {
        std::string words = entry.text;
        for (const std::string* part : {&entry.why, &entry.given, &entry.changes, &entry.detail}) {
            if (!part->empty()) words += "\n" + *part;
        }
        for (const ChatStep& step : entry.steps) words += (words.empty() ? "- " : "\n- ") + step.text;
        ImGui::SetClipboardText(words.c_str());
    }
    ImGui::EndPopup();
}

// Returns whether another one was picked.
bool drawAgentCombo(const KnownAgent*& picked) {
    const KnownAgent* before = picked;
    ImGui::SetNextItemWidth(-1.0f);
    if (!beginCombo("##agent", picked->name.c_str())) return false;
    for (const KnownAgent& agent : knownAgents()) {
        if (ImGui::Selectable(agent.name.c_str(), &agent == picked)) picked = &agent;
        itemTip("%s", agent.note.c_str());
    }
    ImGui::EndCombo();
    return picked != before;
}

// A button at the right end of the line that the cursor is in.
bool rightButton(const char* label, ButtonRole role) {
    const float width = buttonWidth(label);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
    return actionButton(label, role, width);
}

bool pressedStop(const ChatSession& session) {
    ImGui::BeginDisabled(session.stage() == Stage::Stopping);
    const bool pressed = rightButton("Stop", ButtonRole::Plain);
    ImGui::EndDisabled();
    itemTip("Have it leave what it does");
    return pressed;
}

// One of a row of buttons, whose names are the agent's. One that is wider than the window says all of its name under the pointer.
bool answerButton(const std::string& id, const std::string& name, ButtonRole role, bool first) {
    const float room  = ImGui::GetContentRegionAvail().x;
    const float width = std::min(buttonWidth(name.c_str()), room);
    if (!first) flowTo(width);
    ImGui::PushID(id.c_str());
    const bool pressed = actionButton(name.c_str(), role, width);
    ImGui::PopID();
    if (width == room) itemTip("%s", name.c_str());
    return pressed;
}

// What it is for comes first. What it is called is left out where it is only a part of what it is done with, as a command is.
void drawReason(const ChatEntry& work, float most) {
    const bool named = work.given.find(work.text) == std::string::npos && work.changes.find(work.text) == std::string::npos;
    if (work.why.empty() && !named && work.detail.empty()) return;
    beginShortBox("##reason", most);
    if (!work.why.empty()) ImGui::TextWrapped("%s", work.why.c_str());
    if (named)             ImGui::TextWrapped("%s", work.text.c_str());
    // Such as a plan.
    drawBlocks(chatBlocks(work.detail));
    ImGui::EndChild();
}

// What the options of a question in words mean stands beside them, as a person decides by it.
void drawMeaning(const std::string& meaning) {
    if (meaning.empty()) return;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < EditorStyle::px(LEAST_BESIDE)) ImGui::NewLine();
    else                                                                  ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_SECONDARY);
    ImGui::TextWrapped("%s", meaning.c_str());
    ImGui::PopStyleColor();
}

void drawLogins(ChatSession& session) {
    ImGui::TextWrapped("It has to know who you are first. Log in, and it goes on here.");
    std::string picked;
    for (const ChatLogin& login : session.logins()) {
        if (answerButton(login.id, login.name, ButtonRole::Plain, &login == &session.logins().front())) picked = login.id;
        if (!login.tip.empty()) itemTip("%s", login.tip.c_str());
    }
    if (!picked.empty()) session.login(picked);
}

void drawChoice(ChatSession& session, const ChatChoice& choice, bool first) {
    const auto current = std::find_if(choice.values.begin(), choice.values.end(), [&choice](const ChatChoice::Value& value) {
        return value.id == choice.current;
    });
    const char* chosen = current == choice.values.end() ? "" : current->name.c_str();
    const float width  = std::min(comboWidth(chosen), EditorStyle::px(MOST_CHOICE));
    if (!first) flowTo(width);
    ImGui::SetNextItemWidth(width);
    const bool open = beginCombo("##choice", chosen);
    if (!open) {
        itemTip("%s", (choice.name + (choice.tip.empty() ? "" : "\n" + choice.tip)).c_str());
        return;
    }
    for (const ChatChoice::Value& value : choice.values) {
        ImGui::PushID(value.id.c_str());
        if (ImGui::Selectable(value.name.c_str(), value.id == choice.current)) session.choose(choice.id, value.id);
        if (!value.tip.empty()) itemTip("%s", value.tip.c_str());
        ImGui::PopID();
    }
    ImGui::EndCombo();
}

std::string dayAndTime(int64_t moment) {
    const auto time = static_cast<std::time_t>(moment);
    const std::tm* local = std::localtime(&time);
    char text[64] = "";
    if (local) std::strftime(text, sizeof(text), "%A, %d %B, %H:%M", local);
    return text;
}

// Beside what stands there already, how much is left of what @p name says.
void drawShare(const std::string& name, float left, const std::string& tip) {
    const std::string words = name + " " + std::to_string(std::lround(left * 100.0f)) + "%";
    flowTo(ImGui::CalcTextSize(words.c_str()).x);
    ImGui::TextColored(left <= LITTLE_LEFT ? EditorStyle::WARNING : EditorStyle::TEXT_SECONDARY, "%s", words.c_str());
    itemTip("%s", tip.c_str());
}

void drawUsage(const ChatUsage& usage) {
    // One that has begun anew since is not known until the agent tells of it.
    const auto counts = [now = static_cast<int64_t>(std::time(nullptr))](const ChatLimit& limit) { return limit.resets == 0 || limit.resets > now; };
    if (usage.memory || std::any_of(usage.limits.begin(), usage.limits.end(), counts)) ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "Left:");
    if (usage.memory)                          drawShare("memory", *usage.memory, "How much more of this conversation it can keep in mind. An agent whose memory is full sums up what was said, or has to begin anew.");
    for (const ChatLimit& limit : usage.limits) {
        if (!counts(limit)) continue;
        drawShare(limit.name, limit.left, "Of what your account lets it do. " + (limit.resets == 0 ? "It does not say when that begins anew." : "It begins anew on " + dayAndTime(limit.resets) + "."));
    }
    if (!usage.limits.empty() || usage.cost.empty()) return;
    const std::string words = "Cost so far: " + usage.cost;
    if (usage.memory) flowTo(ImGui::CalcTextSize(words.c_str()).x);
    ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", words.c_str());
}

// Switches between the conversation and the terminal of the agent, left of a button as wide as @p beside.
void drawSwitch(bool& inTerminal, float beside) {
    const float side = ImGui::GetFrameHeight();
    const float room = ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x - beside;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, room));
    if (iconToggle("terminal", EditorIcon::Terminal, inTerminal, inTerminal ? "Back to the chat" : "The agent itself, in its terminal", side)) inTerminal = !inTerminal;
    ImGui::SameLine();
}

// The end of the entries, which they scroll to.
void drawProgress(const ChatSession& session) {
    if (session.stage() == Stage::Stopping) {
        ImGui::TextDisabled("Stopping");
        return;
    }
    if (session.stage() != Stage::Answering || session.question()) {
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return;
    }
    const int dots = static_cast<int>(ImGui::GetTime() * DOTS_A_SECOND) % 4;
    ImGui::TextDisabled("Working%.*s", dots, "...");
    const std::string* doing = session.doing();
    if (!doing) return;
    ImGui::SameLine(ImGui::CalcTextSize("Working... ").x);
    ImGui::TextUnformatted(sentenceLine(*doing, ImGui::GetContentRegionAvail().x).c_str());
    itemTip("%s", doing->c_str());
}

// How long it has taken says that it still goes on.
void drawStarting(const ChatSession& session, int seconds, const std::string& lastError) {
    ImGui::Text("Starting %d:%02d", seconds / 60, seconds % 60);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_SECONDARY);
    if (session.name().empty()) ImGui::TextWrapped("The first time can take minutes, as the agent may have to be downloaded.");
    ImGui::TextWrapped("%s", lastError.c_str());
    ImGui::PopStyleColor();
}

// Stands in the empty field, which is ImGui's last item.
void drawHint(const ChatSession& session) {
    const char* hint = session.entries().empty() ? "What shall it do? Try: which lamps are in the scene?"
        : session.stage() == Stage::Ready ? "What shall it do?"
        : "What shall it do next?";
    const ImVec2 inset = ImGui::GetStyle().FramePadding;
    const ImVec2 at(ImGui::GetItemRectMin().x + inset.x, ImGui::GetItemRectMin().y + inset.y);
    const float room = ImGui::GetItemRectSize().x - inset.x * 2.0f;
    ImGui::GetWindowDrawList()->AddText(nullptr, 0.0f, at, ImGui::GetColorU32(ImGuiCol_TextDisabled), hint, nullptr, room);
}

// ImGui itself puts the caret before words that it has not seen yet, and begins a new line with Ctrl+Enter alone.
int steerCaret(ImGuiInputTextCallbackData* data) {
    const bool toEnd = *static_cast<const bool*>(data->UserData);
    if (toEnd) data->CursorPos = data->SelectionStart = data->SelectionEnd = data->BufTextLen;
    if (!ImGui::IsKeyChordPressed(ImGuiMod_Shift | ImGuiKey_Enter)) return 0;
    const auto [from, to] = std::minmax({data->SelectionStart, data->SelectionEnd});
    if (from != to) data->DeleteChars(from, to - from);
    data->InsertChars(data->CursorPos, "\n");
    return 0;
}

} // namespace

void ChatPanel::draw(EditorState& state, Chat& chat) {
    if (knownAgents().empty()) {
        cardNote(Note::Danger, "The list of agents could not be read, and the log says why.");
        return;
    }
    if (!m_agent) pick(state.person.prefs.chatCommand);
    if (m_begun != chat.begun()) forget();
    m_begun = chat.begun();
    ChatSession* session = chat.session();
    Terminal* terminal   = chat.terminal();
    if (!session && !terminal) {
        drawStart(state, chat);
        return;
    }
    // Each conversation has windows of its own, so nothing is scrolled as in the last one.
    ImGui::PushID(m_begun);
    // The foot can grow by more than there is room for, until the entries make room in the next frame.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    // Where a question takes the field away, the arrows and the space of a person who goes on writing would lead to a button and press it.
    if (m_typing) flags |= ImGuiWindowFlags_NoNavInputs;
    ImGui::BeginChild("##chat", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, flags);
    if (session) follow(*session);
    if (pressedEnd(chat)) {
        if (session) withdraw(*session);
        chat.end();
    } else if (terminal && (m_inTerminal || !session)) {
        drawTerminal(state, chat, *terminal);
        // Once the field is there again.
        m_focus = true;
    } else {
        const float room = ImGui::GetContentRegionAvail().y - m_foot;
        drawEntries(*session, std::max(room, ImGui::GetTextLineHeightWithSpacing()));
        const float from = ImGui::GetCursorPosY();
        drawFoot(state, chat, *session);
        m_foot = ImGui::GetCursorPosY() - from;
    }
    ImGui::EndChild();
    ImGui::PopID();
}

void ChatPanel::pick(const std::string& command) {
    m_agent = command.empty() ? &knownAgents().front() : &knownAgent(command);
    if (m_agent->command.empty()) m_command = command;
}

void ChatPanel::forget() {
    m_laid.clear();
    m_setup.reset();
    m_terminalView = {};
    m_inTerminal   = false;
    m_asked        = false;
    m_began        = ImGui::GetTime();
    m_focus        = true;
    m_toEnd        = true;
}

void ChatPanel::follow(ChatSession& session) {
    // Not while the person writes, as the next letters would go to the terminal. Before it has begun there is no field to write in.
    const bool writes = session.stage() != Stage::Connecting && !m_words.empty();
    const bool asks   = session.elsewhere() && (m_asked || !writes);
    if (asks != m_asked) m_inTerminal = asks;
    m_asked = asks;
    // Behind a menu that the person sees, the words wait until it has gone.
    const bool behind  = m_inTerminal && session.inMenu();
    const bool untaken = session.stage() == Stage::Ready && session.elsewhere() && !behind;
    if (untaken || session.stage() == Stage::Ended) withdraw(session);
}

// Draws the agent's name, as it was picked, and what stands beside it.
bool ChatPanel::pressedEnd(Chat& chat) {
    const ChatSession* session = chat.session();
    const std::string& name    = m_agent->command.empty() && session ? session->name() : m_agent->name;
    ImGui::AlignTextToFramePadding();
    sectionLabel(name.empty() ? "Agent" : name.c_str());
    ImGui::SameLine();
    const bool ended  = session ? session->stage() == Stage::Ended : !chat.terminal()->running();
    const char* label = ended ? "Close" : "End";
    if (session && chat.terminal()) drawSwitch(m_inTerminal, buttonWidth(label));
    const bool pressed = rightButton(label, ButtonRole::Plain);
    itemTip(ended ? "Forget this, and pick an agent" : "End the agent's program, and clear its talk from this window");
    return pressed;
}

void ChatPanel::drawStart(EditorState& state, Chat& chat) {
    emptyStateHeading(EditorIcon::Terminal, "Talk to an AI agent", WHAT_IT_DOES, 6);

    bool changed = propRow("Agent", "Who you talk to", [this] { return drawAgentCombo(m_agent); });
    if (m_agent->command.empty()) {
        const char* tip = "The program that starts the agent, by its name or its whole path, and its arguments. One with a space in it stands in double quotes. It is saved as it stands here, so it is no place for a key.";
        changed |= propRow("Command", tip, [this] {
            ImGui::SetNextItemWidth(-1.0f);
            return ImGui::InputText("##v", &m_command);
        });
    }
    if (changed) {
        m_setup.reset();
        chat.forgetRefusal();
    }
    drawBeginning(state, chat, "Start");
    // What came of a press stands below the buttons, where a low window does not reach.
    if (m_toEnd) ImGui::SetScrollHereY(1.0f);
    m_toEnd = false;
}

void ChatPanel::drawBeginning(EditorState& state, Chat& chat, const char* label) {
    cardNote(Note::Info, "%s", m_agent->note.c_str());
    ImGui::TextLinkOpenURL(m_agent->pageSays.c_str(), m_agent->page.c_str());
    ImGui::Spacing();
    if (chat.waitsForWorld()) cardNote(Note::Info, "It starts once the scene is open.");
    drawButtons(state, chat, label);
    if (!chat.refusal().empty()) cardNote(Note::Danger, "%s", chat.refusal().c_str());
}

void ChatPanel::drawButtons(EditorState& state, Chat& chat, const char* label) {
    if (!m_setup) m_setup = setupUse(*m_agent);
    const std::string command = m_agent->command.empty() ? m_command : m_agent->command;
    const bool installs = *m_setup == SetupUse::Installs;
    const char* setup = *m_setup == SetupUse::None ? nullptr : m_agent->setupSays.c_str();
    const float width      = buttonWidth(label);
    const float setupWidth = setup ? buttonWidth(setup) : 0.0f;
    centerNextItem(setup ? setupWidth + ImGui::GetStyle().ItemSpacing.x + width : width);
    if (setup) {
        const bool pressed = actionButton(setup, installs ? ButtonRole::Confirm : ButtonRole::Plain, setupWidth);
        itemTip("In this window, and then the agent starts. %s It runs:\n%s", LETS_IN, m_agent->setup.c_str());
        flowTo(width);
        // What comes of it can be a refusal, which stands below.
        m_toEnd |= pressed;
        if (pressed) chat.prepare(state, *m_agent);
    }
    ImGui::BeginDisabled(command.empty());
    const bool pressed = actionButton(label, installs ? ButtonRole::Plain : ButtonRole::Confirm, width);
    ImGui::EndDisabled();
    if (command.empty()) itemTip("Give the command that starts the agent first");
    else                 itemTip("In this window. %s It runs:\n%s", LETS_IN, command.c_str());
    m_toEnd |= pressed;
    if (pressed) chat.start(state, command);
}

void ChatPanel::drawTerminal(EditorState& state, Chat& chat, Terminal& terminal) {
    const ChatSession* session = chat.session();
    const bool ended  = !terminal.running();
    const bool waits  = session && session->elsewhere() && !ended;
    const bool begins = session && session->stage() == Stage::Connecting;
    std::string next;
    if (ended)         next = "It has ended, and its last words stand below.";
    else if (!session) next = "This gets " + m_agent->name + " ready. The agent starts here once it is done.";
    else if (waits)    next = session->name() + " waits for you here. The arrow keys choose, and Enter goes on.";
    else               next = "This is the agent itself, with the same talk.";
    if (session && !ended && !begins) next += " The lit button leads back to the chat.";
    ImGui::PushStyleColor(ImGuiCol_Text, waits ? EditorStyle::ACCENT_HOV : EditorStyle::TEXT_SECONDARY);
    ImGui::TextWrapped("%s", next.c_str());
    ImGui::PopStyleColor();
    if (ended) drawButtons(state, chat, "Start Again");
    // Those begin another one.
    if (chat.terminal() == &terminal) m_terminalView.draw(terminal);
}

void ChatPanel::drawEntries(ChatSession& session, float height) {
    const std::vector<ChatEntry>& entries = session.entries();
    m_laid.resize(entries.size());
    ImGui::BeginChild("##entries", ImVec2(0.0f, height));
    if (const float width = ImGui::GetContentRegionAvail().x; width != m_width) {
        m_width = width;
        for (Laid& laid : m_laid) laid.settled = false;
    }
    // Read before the entries can move it.
    const bool held = std::any_of(m_laid.begin(), m_laid.end(), [](const Laid& laid) { return laid.held; });
    m_toEnd |= !held && ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
    const float top    = ImGui::GetScrollY();
    const float bottom = top + ImGui::GetWindowHeight();
    float y = 0.0f;
    for (size_t i = 0; i < entries.size(); ++i) {
        // The agent took its plan away.
        if (entries[i].kind == Kind::Plan && entries[i].steps.empty()) continue;
        Laid& laid = m_laid[i];
        const bool inRow = i > 0 && entries[i].kind == Kind::Work && entries[i - 1].kind == Kind::Work;
        if (i > 0) y += EditorStyle::px(inRow ? EditorStyle::TIGHT : EditorStyle::GUTTER);
        const bool known = laid.settled && laid.id == entries[i].id && laid.length == lengthOf(entries[i]);
        if (!known || (y + laid.height > top && y < bottom)) {
            ImGui::SetCursorPosY(y);
            ImGui::PushID(static_cast<int>(i));
            drawEntry(entries[i], laid);
            ImGui::PopID();
        }
        y += laid.height;
    }
    ImGui::SetCursorPosY(y + EditorStyle::px(EditorStyle::TIGHT));
    drawProgress(session);
    drawWaiting(session);
    if (m_toEnd) ImGui::SetScrollHereY(1.0f);
    m_toEnd = false;
    ImGui::EndChild();
}

void ChatPanel::drawEntry(const ChatEntry& entry, Laid& laid) {
    if (laid.id != entry.id) {
        laid    = {};
        laid.id = entry.id;
    }
    if (laid.length != lengthOf(entry)) {
        laid.length = lengthOf(entry);
        laid.blocks = entry.kind == Kind::Agent ? chatBlocks(entry.text) : std::vector<ChatBlock>{};
    }
    ImGui::BeginGroup();
    switch (entry.kind) {
        case Kind::Person:
            beginBox("##person", EditorStyle::RAISED);
            ImGui::TextWrapped("%s", entry.text.c_str());
            ImGui::EndChild();
            break;
        case Kind::Agent: drawBlocks(laid.blocks); break;
        case Kind::Work:  drawWork(entry, laid); break;
        case Kind::Plan:  drawPlan(entry.steps); break;
        case Kind::Note:  cardNote(Note::Info, "%s", entry.text.c_str()); break;
        case Kind::Fault: cardNote(Note::Danger, "%s", entry.text.c_str()); break;
    }
    ImGui::EndGroup();
    const float height = ImGui::GetItemRectSize().y;
    laid.settled = height == laid.height;
    laid.height  = height;
    laid.held   &= !laid.settled;
    drawCopyMenu(entry);
}

void ChatPanel::drawWork(const ChatEntry& entry, Laid& laid) {
    const WorkSign sign = signOf(entry.state);
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const float  side   = ImGui::GetFrameHeight();
    const bool   more   = !entry.why.empty() || !entry.given.empty() || !entry.changes.empty() || !entry.detail.empty();
    if (ImGui::InvisibleButton("##work", ImVec2(m_width, side)) && more) {
        laid.opened = !laid.opened;
        // It stays under the pointer.
        laid.held = true;
        m_toEnd   = false;
    }
    itemTip("%s\n%s", entry.text.c_str(), sign.tip);

    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const bool hovered = more && ImGui::IsItemHovered();
    const float midY   = at.y + side * 0.5f;
    const float right  = at.x + m_width;
    const float radius = side * ICON_SHARE;
    if (hovered) dl->AddRectFilled(at, ImVec2(right, at.y + side), ImGui::GetColorU32(EditorStyle::RAISED), EditorStyle::px(EditorStyle::RADIUS_FIELD));
    drawEditorIcon(dl, sign.icon, ImVec2(at.x + side * 0.5f, midY), radius, ImGui::GetColorU32(sign.ink));
    const ImVec2 textAt(at.x + side + EditorStyle::px(EditorStyle::TIGHT), midY - ImGui::GetTextLineHeight() * 0.5f);
    const ImU32 ink = ImGui::GetColorU32(hovered ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    drawElided(dl, textAt, ink, entry.text, right - (more ? side : 0.0f) - textAt.x);
    if (!more) return;

    const EditorIcon chevron = laid.opened ? EditorIcon::ChevronDown : EditorIcon::ChevronRight;
    drawEditorIcon(dl, chevron, ImVec2(right - side * 0.5f, midY), radius, ink);
    if (!laid.opened) return;
    const float most = EditorStyle::px(MOST_DETAIL);
    if (!entry.why.empty()) ImGui::TextWrapped("%s", entry.why.c_str());
    drawGiven(entry, most);
    drawLines("##detail", linesOf(entry.detail), false, most);
}

void ChatPanel::drawWaiting(ChatSession& session) {
    if (session.waiting().empty()) return;
    // An agent that is Ready is taking them, and tells so in a moment.
    const bool goes = session.stage() == Stage::Ready;
    beginBox("##waiting", EditorStyle::RAISED);
    const ImVec2 at = ImGui::GetCursorPos();
    ImGui::BeginGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_SECONDARY);
    ImGui::TextWrapped("%s", session.waiting().c_str());
    EditorStyle::pushCaptionFont();
    if (!goes) ImGui::TextWrapped("Goes out when it is done. A click takes it back.");
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    const ImVec2 size = ImGui::GetItemRectSize();
    ImGui::SetCursorPos(at);
    const bool pressed = !goes && ImGui::InvisibleButton("##back", size);
    if (!goes && ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::EndChild();
    if (pressed) withdraw(session);
}

void ChatPanel::drawFoot(EditorState& state, Chat& chat, ChatSession& session) {
    ImGui::Spacing();
    if (session.elsewhere() && session.stage() != Stage::Ended) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::ACCENT_HOV);
        ImGui::TextWrapped("%s may wait for you in its terminal, which the button beside End shows.", session.name().c_str());
        ImGui::PopStyleColor();
    }
    switch (session.stage()) {
        case Stage::Connecting:
            drawStarting(session, static_cast<int>(ImGui::GetTime() - m_began), chat.lastError());
            break;
        case Stage::Login:
            cardNote(Note::Info, "%s", m_agent->note.c_str());
            drawLogins(session);
            break;
        case Stage::LoggingIn:
            ImGui::TextWrapped("It logs you in. Look into your browser, where it may have opened a page.");
            break;
        case Stage::Ready:
        case Stage::Answering:
        case Stage::Stopping:
            if (!session.question()) {
                m_answer = {};
                drawField(session);
                return;
            }
            drawQuestion(session);
            // Once the field is there again.
            m_focus = true;
            break;
        case Stage::Ended:
            drawBeginning(state, chat, "Start Again");
            break;
    }
    // Without the field, what the person goes on typing would be shortcuts of the editor. It stands in the field once that is back.
    m_typing = m_typing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (!m_typing) return;
    ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
    char letter[5];
    for (const ImWchar typed : ImGui::GetIO().InputQueueCharacters) m_words.append(letter, static_cast<size_t>(ImTextCharToUtf8(letter, typed)));
}

// The agent waits until one of the answers is picked or written, or Stop.
void ChatPanel::drawQuestion(ChatSession& session) {
    const ChatQuestion& question = *session.question();
    const bool leave = question.words.empty();
    if (m_answer.question != question.request) m_answer = {question.request, ImGui::GetTime(), {}, {}};
    // One that follows on another is not scrolled as that one was.
    ImGui::PushID(question.request.c_str());
    const float high = ImGui::GetWindowHeight();
    beginBox("##question", EditorStyle::RAISED);
    sectionLabel(leave ? "It asks before it does this:" : question.several ? "It wants to know, and takes several:" : "It wants to know:");
    // It stands in the field again once that is back.
    if (const char* kept = "Your words are kept"; !m_words.empty()) {
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x >= ImGui::CalcTextSize(kept).x) ImGui::TextDisabled("%s", kept);
        else                                                                 ImGui::NewLine();
    }
    std::string answer;
    if (leave) {
        if (const ChatEntry* work = session.work(question.work)) {
            drawReason(*work, high * MOST_ASKED);
            drawGiven(*work, high * MOST_ASKED);
        }
        answer = drawOptions(question);
        flowTo(buttonWidth("Stop"));
    } else {
        // What is higher scrolls, so that the field for the answer stays in sight.
        const float room = std::max(high - ImGui::GetFrameHeightWithSpacing() * OTHER_ROWS, ImGui::GetFrameHeight());
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, room));
        ImGui::BeginChild("##options", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY);
        ImGui::TextWrapped("%s", question.words.c_str());
        answer = drawOptions(question);
        ImGui::EndChild();
        if (const std::string own = drawOwnWords(question); !own.empty()) answer = own;
        ImGui::SameLine();
    }
    const bool stopped = pressedStop(session);
    ImGui::EndChild();
    ImGui::PopID();
    if (stopped)              session.cancel();
    else if (!answer.empty()) session.answer(answer);
}

std::string ChatPanel::drawOptions(const ChatQuestion& question) {
    const bool unread = ImGui::GetTime() - m_answer.came < UNREAD;
    const bool leave  = question.words.empty();
    std::string answer;
    // Whether the next one goes on along the line.
    bool row = false;
    for (const ChatQuestion::Option& option : question.options) {
        const ButtonRole role = option.once ? ButtonRole::Confirm : ButtonRole::Plain;
        const auto picked = std::find(m_answer.picked.begin(), m_answer.picked.end(), option.id);
        bool on = picked != m_answer.picked.end();
        if (!question.several) {
            if (answerButton(option.id, option.name, role, !row) && !unread) answer = option.id;
        } else {
            if (row) flowTo(pillSize(option.name.c_str()).x);
            if (toggleChip(option.name.c_str(), &on, EditorStyle::ACCENT)) {
                if (on) m_answer.picked.push_back(option.id);
                else    m_answer.picked.erase(picked);
            }
        }
        if (leave && !option.tip.empty()) itemTip("%s", option.tip.c_str());
        if (!leave)                       drawMeaning(option.tip);
        row = leave || option.tip.empty();
    }
    return answer;
}

std::string ChatPanel::drawOwnWords(const ChatQuestion& question) {
    const float width  = buttonWidth("Answer");
    const float beside = ImGui::GetContentRegionAvail().x - width - buttonWidth("Stop") - ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SetNextItemWidth(beside < EditorStyle::px(LEAST_BESIDE) ? -1.0f : beside);
    // A person who has just said something, and nothing since, can write the answer at once.
    if (m_typing && m_words.empty()) ImGui::SetKeyboardFocusHere();
    const char* hint = question.options.empty() ? "In your own words" : "Or in your own words";
    bool given = ImGui::InputTextWithHint("##answer", hint, &m_answer.words, ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::IsItemActive()) m_typing = false;
    flowTo(width);
    std::string all;
    for (const std::string& picked : m_answer.picked)                all += (all.empty() ? "" : ", ") + picked;
    if (m_answer.words.find_first_not_of(' ') != std::string::npos) all += (all.empty() ? "" : ", ") + m_answer.words;
    ImGui::BeginDisabled(all.empty());
    given |= actionButton("Answer", ButtonRole::Confirm, width);
    ImGui::EndDisabled();
    // The next question can be answered at once too.
    m_typing |= given;
    return given ? all : std::string();
}

void ChatPanel::drawField(ChatSession& session) {
    const float pad = ImGui::GetStyle().FramePadding.y * 2.0f;
    const ImVec2 box(-1.0f, ImGui::GetTextLineHeight() * FIELD_LINES + pad);
    const std::string before = m_words;

    // By the time an agent is ready, the person may be typing elsewhere. The field has the keyboard in the frame after it was given it.
    const bool focused = m_focus && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    bool given = std::exchange(m_given, focused);
    m_focus = false;
    if (focused) {
        // ImGui has the words that stood here last, and others may have come back since.
        if (ImGuiInputTextState* last = ImGui::GetInputTextState(ImGui::GetID("##words"))) last->ReloadUserBufAndKeepSelection();
        ImGui::SetKeyboardFocusHere();
    }
    const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine
        | ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackAlways;
    const bool entered = ImGui::InputTextMultiline("##words", &m_words, box, flags, steerCaret, &given);
    m_typing = focused || ImGui::IsItemActive();
    // ImGui's Escape takes back what was typed, which can be a long message.
    if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape)) m_words = before;
    if (m_words.empty()) drawHint(session);

    const bool ready = session.stage() == Stage::Ready;
    for (const ChatChoice& choice : session.choices()) {
        ImGui::PushID(choice.id.c_str());
        drawChoice(session, choice, &choice == &session.choices().front());
        ImGui::PopID();
    }
    if (!session.choices().empty()) flowTo(buttonWidth(ready ? "Send" : "Stop"));
    const bool blank = m_words.find_first_not_of(" \t\n") == std::string::npos;
    bool sent = entered;
    if (ready) {
        ImGui::BeginDisabled(blank);
        sent |= rightButton("Send", ButtonRole::Confirm);
        ImGui::EndDisabled();
        itemTip("Enter. Shift+Enter begins a new line.");
    } else if (pressedStop(session)) {
        session.cancel();
        m_focus = true;
    }
    drawUsage(session.usage());

    if (!sent) return;
    m_focus  = true;
    m_typing = true;
    if (blank) return;
    session.say(m_words);
    m_words.clear();
    m_toEnd = true;
}

void ChatPanel::withdraw(ChatSession& session) {
    const std::string waiting = session.withdraw();
    if (waiting.empty()) return;
    m_words = waiting + (m_words.empty() ? "" : "\n" + m_words);
    m_focus = true;
}

} // namespace Vkm::Engine
