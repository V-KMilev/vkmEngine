#include "chat/chat_session.h"

#include <algorithm>
#include <utility>

namespace Vkm::Engine {

namespace {

using Kind  = ChatEntry::Kind;
using State = ChatEntry::State;
using Step  = ChatStep::State;

// The entry, or null. It is const where the entries are.
template<typename Entries>
auto* findIn(Entries& entries, Kind kind, const std::string& id) {
    const auto found = std::find_if(entries.rbegin(), entries.rend(), [&](const ChatEntry& entry) { return entry.kind == kind && entry.id == id; });
    return found == entries.rend() ? nullptr : &*found;
}

} // namespace

void ChatSession::say(const std::string& text) {
    m_talk.waiting.push_back(text);
    if (m_talk.stage == Stage::Ready) becomeReady();
}

std::string ChatSession::withdraw() { return withdraw(m_talk.waiting.size()); }

// An agent that offers no logins and no choices has nothing to do here.
void ChatSession::login(const std::string&) {}
void ChatSession::choose(const std::string&, const std::string&) {}

void ChatSession::end(const std::string& why) {
    if (m_talk.stage == Stage::Ended) return;
    settle();
    m_talk.questions.clear();
    add(Kind::Fault, why);
    m_talk.stage = Stage::Ended;
}

const std::string* ChatSession::doing() const {
    const std::string* newest = nullptr;
    for (auto entry = m_talk.entries.rbegin(); entry != m_talk.entries.rend() && entry->kind != Kind::Person; ++entry) {
        for (const ChatStep& step : entry->steps) {
            if (step.state == Step::Now) return &step.text;
        }
        if (!newest && entry->state == State::Runs && !entry->text.empty()) newest = &entry->text;
    }
    return newest;
}

const ChatEntry* ChatSession::work(const std::string& id) const { return findIn(m_talk.entries, Kind::Work, id); }

void ChatSession::becomeReady() {
    m_talk.stage = Stage::Ready;
    if (!m_talk.waiting.empty()) prompt();
}

bool ChatSession::isCommand(const std::string& text) { return text.rfind('/', 0) == 0; }

size_t ChatSession::next() const {
    const auto command = std::find_if(m_talk.waiting.begin(), m_talk.waiting.end(), isCommand);
    const auto before  = static_cast<size_t>(command - m_talk.waiting.begin());
    return before == 0 && command != m_talk.waiting.end() ? 1 : before;
}

std::string ChatSession::waiting(size_t count) const {
    std::string words;
    for (size_t i = 0; i < std::min(count, m_talk.waiting.size()); ++i) words += (i ? "\n" : "") + m_talk.waiting[i];
    return words;
}

std::string ChatSession::withdraw(size_t count) {
    std::string words = waiting(count);
    const auto from   = m_talk.waiting.begin();
    m_talk.waiting.erase(from, from + static_cast<std::ptrdiff_t>(std::min(count, m_talk.waiting.size())));
    m_talk.going = 0;
    return words;
}

ChatEntry& ChatSession::add(Kind kind, std::string text, std::string id) {
    ChatEntry& entry = m_talk.entries.emplace_back();
    entry.kind = kind;
    entry.text = std::move(text);
    entry.id   = std::move(id);
    return entry;
}

ChatEntry* ChatSession::find(Kind kind, const std::string& id) { return findIn(m_talk.entries, kind, id); }

void ChatSession::dropQuestions() {
    std::vector<ChatQuestion> helpers;
    for (ChatQuestion& question : std::exchange(m_talk.questions, {})) {
        const ChatEntry* asks = work(question.work);
        if (asks && !asks->by.empty()) helpers.push_back(std::move(question));
        else                           leave(question);
    }
    m_talk.questions = std::move(helpers);
}

void ChatSession::settle() {
    dropQuestions();
    for (ChatEntry& entry : m_talk.entries) {
        if (entry.kind == Kind::Work && entry.state == State::Runs && entry.by.empty()) entry.state = State::Stopped;
        for (ChatStep& step : entry.steps) {
            if (step.state == Step::Now) step.state = Step::Ahead;
        }
    }
}

} // namespace Vkm::Engine
