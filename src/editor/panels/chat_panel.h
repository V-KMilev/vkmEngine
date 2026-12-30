#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chat/chat_text.h"
#include "panels/terminal_view.h"

namespace Vkm::Engine {

class Chat;
class ChatSession;
class Terminal;
enum class SetupUse : uint8_t;
struct ChatEntry;
struct ChatQuestion;
struct EditorState;
struct KnownAgent;

/// The AI Chat window: starts an agent, shows what it says and does, or the terminal that it runs in, and passes on what the person writes.
class ChatPanel {
    public:
        ChatPanel() = default;
        ~ChatPanel() = default;

        ChatPanel(const ChatPanel& other) = delete;
        ChatPanel& operator=(const ChatPanel& other) = delete;

        ChatPanel(ChatPanel && other) = delete;
        ChatPanel& operator=(ChatPanel && other) = delete;

    public:
        /**
         * @brief Draw the content of the window.
         *
         * @param state Its preferences remember the command that starts the agent.
         * @param chat  The window starts and ends its conversation.
         */
        void draw(EditorState& state, Chat& chat);

    private:
        /// How an entry was drawn last.
        struct Laid {
            std::string            id;               ///< ChatEntry::id. Another entry can stand at its place now.
            std::vector<ChatBlock> blocks;           ///< What an agent wrote.
            size_t                 length  = 0;      ///< Of the entry's words then. Others have to be read again.
            float                  height  = 0.0f;   ///< In screen pixels. 0 before it is drawn at the window's width.
            bool                   settled = false;  ///< Whether it was as high the time before. ImGui knows how high a box is once it has drawn it.
            bool                   opened  = false;  ///< Whether the detail of work shows.
            bool                   held    = false;  ///< Whether the person opened or closed it and it has not settled since, so that the window stays where it is.
        };

        /// What the person has picked and written so far as the answer to a question, and nothing for the next one.
        struct Answer {
            std::string              question;    ///< ChatQuestion::request.
            double                   came = 0.0;  ///< ImGui's time when the question was first drawn.
            std::vector<std::string> picked;      ///< ChatQuestion::Option::id, where it takes several.
            std::string              words;
        };

    private:
        /// Pick the agent that a command starts, or the first of them for an empty one.
        void pick(const std::string& command);

        /// Another program has begun, so nothing of the last one is left in the window.
        void forget();

        /// Decide whether the terminal of the agent stands in place of the conversation, and take back the words that it did not take.
        void follow(ChatSession& session);

        /// Draw the line at the top of the window, and return whether the person leaves what is in it.
        bool pressedEnd(Chat& chat);

        /// Draw the choice of an agent, while none runs.
        void drawStart(EditorState& state, Chat& chat);

        /**
         * @brief Draw what the picked agent needs, the buttons that begin with it, and what came of the last press.
         *
         * @param state Its preferences remember the command.
         * @param chat  The buttons start the agent, or its setup.
         * @param label Of the button that starts the agent.
         */
        void drawBeginning(EditorState& state, Chat& chat, const char* label);
        void drawButtons(EditorState& state, Chat& chat, const char* label);

        /// Draw the terminal, and above it what the person does there next.
        void drawTerminal(EditorState& state, Chat& chat, Terminal& terminal);

        /**
         * @brief Draw what was said and done, which follows what comes while it is scrolled to its end.
         *
         * @param session A click may take the words back that wait in it.
         * @param height  In screen pixels.
         */
        void drawEntries(ChatSession& session, float height);
        void drawEntry(const ChatEntry& entry, Laid& laid);
        void drawWork(const ChatEntry& entry, Laid& laid);
        void drawWaiting(ChatSession& session);

        /// Draw what the conversation needs from the person next: a start, a login, an answer or words.
        void drawFoot(EditorState& state, Chat& chat, ChatSession& session);

        /// Draw what the agent asks, in the place of the field until it is answered, so that no words that were begun for the conversation are the answer.
        void drawQuestion(ChatSession& session);

        /// Draw the options, and return the one that is picked, or none where the question takes several, which m_answer has then.
        std::string drawOptions(const ChatQuestion& question);

        /// Draw the field for an answer in the person's words, and return it once they give it, with what they picked before it.
        std::string drawOwnWords(const ChatQuestion& question);

        void drawField(ChatSession& session);

        /// Move the words that wait in the conversation back into the field, before those that stand there.
        void withdraw(ChatSession& session);

    private:
        const KnownAgent* m_agent = nullptr;  ///< The one that is picked. Null before the window is first drawn.
        std::string       m_command;          ///< Starts the last of knownAgents(), as the person typed it.
        int               m_begun = 0;        ///< Chat::begun() when the window was last drawn.
        double            m_began = 0.0;      ///< ImGui's time when that program began.

        std::optional<SetupUse> m_setup;  ///< Of the picked agent. None until its buttons are drawn, as it is no work for each frame.

        TerminalView m_terminalView;
        bool         m_inTerminal = false;  ///< Whether the terminal stands in place of the conversation.
        bool         m_asked      = false;  ///< Whether it came by itself, as the agent waits for something in it (ChatSession::elsewhere()).

        std::string m_words;           ///< What the person writes.
        bool        m_typing = false;  ///< Whether the person was writing there when the field was drawn last, and went nowhere else since.
        bool        m_focus  = true;   ///< Whether the field for words gets the keyboard when it is drawn next.
        bool        m_given  = false;  ///< Whether it was given the keyboard when it was drawn last.
        Answer      m_answer;

        std::vector<Laid> m_laid;           ///< One for each entry.
        float             m_width = 0.0f;   ///< In screen pixels, that the entries were drawn at.
        float             m_foot  = 0.0f;   ///< The height of what is below the entries, as it was drawn last.
        bool              m_toEnd = false;  ///< Whether the window scrolls to its end when it is drawn next.
};

} // namespace Vkm::Engine
