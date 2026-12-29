#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chat/chat_usage.h"

namespace Vkm::Engine {

/// One step of an agent's plan.
struct ChatStep {
    enum class State : uint8_t { Ahead, Now, Done };

    std::string text;
    State       state = State::Ahead;
};

/// One thing that stands in a conversation.
struct ChatEntry {
    enum class Kind : uint8_t {
        Person,  ///< What the person wrote.
        Agent,   ///< What the agent wrote, as Markdown.
        Work,    ///< Something that the agent does, such as a call of a tool.
        Plan,    ///< What the agent is about to do. It changes where it stands.
        Note,    ///< What there is to know of the agent itself.
        Fault,   ///< Why something did not work.
    };

    /// How far the work has come.
    enum class State : uint8_t { Runs, Done, Failed, Stopped };

    Kind        kind  = Kind::Note;
    std::string text;
    std::string id;                   ///< The agent's own name for the work or the message, by which it goes on with it.
    std::string by;                   ///< Of work: the helper of the agent that does it, such as "Explore". Empty for the agent itself.
    std::string tool;                 ///< Of work: the editor's tool that it calls, such as "edit". Empty for any other.
    State       state = State::Done;  ///< Of work.
    std::string why;                  ///< Of work: what it is for, in the agent's words, or empty.
    std::string given;                ///< Of work: what it is done with, a line for each argument of the tool.
    std::string changes;              ///< Of work: the file that it changes, and below it each line that goes, after "- ", and that comes, after "+ ".
    std::string detail;               ///< Of work: what came of it.

    std::vector<ChatStep> steps;      ///< Of a plan. None once the agent has dropped it.
};

/// A choice that the agent offers for the conversation, such as its model.
struct ChatChoice {
    struct Value {
        std::string id;
        std::string name;
        std::string tip;
    };

    std::string        id;
    std::string        name;
    std::string        tip;      ///< What there is to know before one picks, or empty.
    std::string        current;  ///< The id of the value that counts now.
    std::vector<Value> values;
};

/// Something that the agent does only when the person allows it, or that it wants to know.
struct ChatQuestion {
    struct Option {
        std::string id;
        std::string name;
        std::string tip;
        bool        once = false;  ///< Whether it allows this one thing, and nothing after it.
    };

    std::string         request;  ///< The agent's own name for the question.
    std::string         work;     ///< ChatEntry::id of what it wants to do.
    std::string         words;    ///< What it wants to know, which the person may answer in words of their own too. Empty where it asks for leave.
    std::vector<Option> options;
    bool                several = false;  ///< Whether the answer may be more than one of them, with commas between.
};

/// A way to log in that the agent offers and carries out itself, as in a browser that it opens.
struct ChatLogin {
    std::string id;
    std::string name;
    std::string tip;
};

/**
 * @brief One conversation with an AI agent, as a window shows it.
 *
 * A class for each way to speak with an agent writes it: AcpSession and ClaudeCodeSession. The person's part is say(), answer() and the rest.
 */
class ChatSession {
    public:
        enum class Stage : uint8_t {
            Connecting,  ///< The agent is greeted, and begins a conversation.
            Login,       ///< It waits for login().
            LoggingIn,
            Ready,       ///< It waits for say().
            Answering,
            Stopping,    ///< It was told to leave what it does, and has not said yet that it did.
            Ended,
        };

    public:
        virtual ~ChatSession() = default;

        ChatSession(const ChatSession& other) = delete;
        ChatSession& operator=(const ChatSession& other) = delete;

        ChatSession(ChatSession && other) = delete;
        ChatSession& operator=(ChatSession && other) = delete;

    public:
        /**
         * @brief Say @p text to the agent, which answers no question().
         *
         * Until the agent is Ready the words wait, below those that are waiting() already. An agent that has Ended leaves them for withdraw().
         */
        void say(const std::string& text);

        /// Give the words that wait back to the person, and forget them.
        std::string withdraw();

        /// Answer question() with the option @p id, or with words where it has ChatQuestion::words.
        virtual void answer(const std::string& id) = 0;

        /// Have the agent leave what it does, after which it is Ready.
        virtual void cancel() = 0;

        /// Have the agent log the person in by the way @p id of logins(), after which it goes on.
        virtual void login(const std::string& id);

        /// Pick the value @p value of the choice @p id, which is one of choices(), in place of what was picked before.
        virtual void choose(const std::string& id, const std::string& value);

        /**
         * @brief End the conversation, and leave it to read.
         *
         * @param why Stands as its last entry, as a fault.
         */
        virtual void end(const std::string& why);

    public:
        Stage stage() const { return m_talk.stage; }

        /// What the agent calls itself, or empty until it has said so.
        const std::string& name() const { return m_talk.name; }

        const std::vector<ChatEntry>& entries() const { return m_talk.entries; }

        /**
         * @brief The person's words that the agent has not taken yet, or empty.
         *
         * They go out once it is Ready.
         */
        std::string waiting() const { return waiting(m_talk.waiting.size()); }

        /// Whether the agent waits for something that only its own program shows, in its terminal.
        bool elsewhere() const { return m_talk.elsewhere != Elsewhere::Nothing; }

        /// Whether that is what a command brought there, such as a menu, after which what is waiting() goes out.
        bool inMenu() const { return m_talk.elsewhere == Elsewhere::Menu; }

        /// What the agent is at, by the step of its plan or else by the newest work that runs, or null when it does not say.
        const std::string* doing() const;

        const std::vector<ChatChoice>& choices() const { return m_talk.choices; }

        /// What is left to the agent, which changes with each of its answers.
        const ChatUsage& usage() const { return m_talk.usage; }

        const std::vector<ChatLogin>& logins() const { return m_talk.logins; }

        /// What the agent waits to be told, the first of several, or null.
        const ChatQuestion* question() const { return m_talk.questions.empty() ? nullptr : &m_talk.questions.front(); }

        /// The work that the agent calls @p id, or null.
        const ChatEntry* work(const std::string& id) const;

    protected:
        /// What waits for the person in the agent's own terminal.
        enum class Elsewhere {
            Nothing,
            Menu,   ///< What a command of theirs brought there.
            Other,  ///< Such as a question of its own, or words that it did not take.
        };

        /// What the conversation holds.
        struct Talk {
            Stage       stage     = Stage::Connecting;
            std::string name;
            Elsewhere   elsewhere = Elsewhere::Nothing;

            std::vector<std::string>  waiting;    ///< Each text as it was said, the oldest first.
            size_t                    going = 0;  ///< How many of those are on their way, and the agent has not told yet that it has them.
            std::vector<ChatEntry>    entries;    ///< The oldest first.
            std::vector<ChatChoice>   choices;
            ChatUsage                 usage;
            std::vector<ChatLogin>    logins;
            std::vector<ChatQuestion> questions;  ///< The oldest first.
        };

    protected:
        ChatSession() = default;

        Talk& talk() { return m_talk; }

        /// The agent is Ready, and words are waiting(): say them to it.
        virtual void prompt() = 0;

        /// Whether it is no message but an order to the agent's own program, such as "/compact".
        static bool isCommand(const std::string& text);

        /// How many of the texts that wait go out next, as one message: those before a command, or a command alone, as what followed it would be a part of it.
        size_t next() const;

        /// The first @p count texts that wait, as one.
        std::string waiting(size_t count) const;

        /// The same, and forget them, after which none counts as on its way.
        std::string withdraw(size_t count);

        /// Tell the agent that a question gets no answer.
        virtual void leave(const ChatQuestion& question) = 0;

        /// The agent takes words now, and gets those that wait.
        void becomeReady();

        ChatEntry& add(ChatEntry::Kind kind, std::string text, std::string id = {});

        /// The newest entry of @p kind that the agent calls @p id, or null.
        ChatEntry* find(ChatEntry::Kind kind, const std::string& id);

        /// Leave the agent's own questions without an answer, but not those of its helpers.
        void dropQuestions();

        /// The agent's own work runs no more, and it asks nothing, while its helpers go on.
        void settle();

    private:
        Talk m_talk;
};

} // namespace Vkm::Engine
