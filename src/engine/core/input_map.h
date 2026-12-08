#pragma once

#include <cstdint>
#include <bitset>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_platform/input/input_state.h"

#include "base/fnv1a.h"

#include "input/input_binding.h"
#include "input/input_command.h"

namespace Vkm::Engine {

/**
 * @brief Action names the engine itself reads.
 */
namespace InputActions {
    inline constexpr const char* UI_CLICK = "UI/Click";  ///< The game UI's click: an action, so a player can rebind it (docs/input.md, "What the engine binds").

} // namespace InputActions

/**
 * @brief Named actions resolved from physical bindings, sampled once a frame before any system runs.
 *
 * The frame queries serve frame-rate work only. A fixed update reads the tick's InputCommand, which beginTick() builds from the edges latched between ticks.
 */
class InputMap {
    public:
        InputMap();
        ~InputMap() = default;

        InputMap(const InputMap& other) = delete;
        InputMap& operator=(const InputMap& other) = delete;

        InputMap(InputMap && other) = delete;
        InputMap& operator=(InputMap && other) = delete;

    public:
        /**
         * @brief Set the game's actions, the whole set, as project.json lists them.
         *
         * Their command slots follow the engine's own in name order, so two ends listing the same actions agree. A binding the player saved replaces an action's own.
         *
         * @param actions Each action with its default bindings.
         */
        void setActions(std::vector<InputAction> actions);

        /**
         * @brief Set the player's own bindings for @p action, keeping its defaults, and write them to the player's file.
         *
         * @param action   An action setActions named; any other is refused with a warning.
         * @param bindings The controls that feed it now.
         */
        void rebind(std::string_view action, std::vector<InputBinding> bindings);

        /**
         * @brief Put every action back to its defaults, forgetting the player's bindings.
         */
        void resetBindings();

        /**
         * @brief Keep the player's bindings in @p file: read now, written as they change.
         *
         * Only actions rebound away from their defaults are written. One read for an action not yet listed waits for setActions; an entry that cannot be read is skipped with a warning.
         *
         * @param file The player's file, in Roots::playerRoot.
         */
        void persistBindingsIn(std::filesystem::path file);

        /**
         * @brief The bindingName of @p action's first binding, for a hint on screen.
         *
         * @param action Action name.
         * @return Empty when it has none.
         */
        std::string keyName(std::string_view action) const;

        /**
         * @brief The bindings feeding @p action now.
         *
         * @param action Action name.
         * @return Empty if the action is undefined.
         */
        const std::vector<InputBinding>& bindings(std::string_view action) const;

        /**
         * @brief Sample every action from @p input, once a frame before the systems run, and latch edges for the next command.
         *
         * A binding struck this frame reads as down, so a tap shorter than a frame is held for one. A device the host's UI holds reads as untouched, the pointer's position aside. A press belongs to whoever held the device when it began, until let go; one begun over a blocking game UI element is down for UI_CLICK alone.
         *
         * @param input         The frame's device state.
         * @param hostsPointer  The host's UI holds the pointer this frame (HostChrome::capturePointer).
         * @param hostsKeyboard The host's UI holds the keyboard this frame (HostChrome::captureKeyboard).
         */
        void update(const Platform::InputState& input, bool hostsPointer, bool hostsKeyboard);

        /**
         * @brief Give where the game's UI blocks the pointer, as last laid out, in window pixels.
         *
         * The pointer is over the UI (pointerOverUI) while inside one, tested now and at each update() where the pointer is then.
         *
         * @param areas Each blocking element's visible rect: x, y, width, height.
         */
        void setPointerBlockers(const std::vector<glm::vec4>& areas) {
            m_blockers.assign(areas.begin(), areas.end());
            m_blockersKnown = true;
            m_pointerOverUI = pointerInBlockers();
        }

        /**
         * @brief Drop the edges latched since the last command.
         *
         * For a frame no tick follows; otherwise the next tick would get every press made meanwhile.
         */
        void discardPendingEdges();

        /**
         * @brief Forget every latched edge and value, then define the engine's actions and the game's again.
         *
         * A press held across a reset stays with its holder until let go; commands are still numbered by tick.
         */
        void reset();

        /**
         * @brief Build the command for @p tick from everything since the last one, once a fixed step before the systems run.
         *
         * It clears the latch, so a keypress reads as pressed on one tick only.
         *
         * @param tick The tick the command drives.
         */
        void beginTick(uint32_t tick);

        /**
         * @brief Set where the player looks, for the commands that follow (InputCommand::view).
         *
         * @param view The orientation input is aimed with from now on.
         */
        void setView(const glm::quat& view) { m_view = view; }

        /**
         * @brief Set what the game sends beside the actions, for the commands that follow (InputCommand::payload).
         *
         * Every command carries it until it changes; what must arrive once is a message (NetSession::sendMessage).
         *
         * @param bytes What to send.
         * @param size  Up to MAX_COMMAND_PAYLOAD; 0 clears it.
         * @return False, keeping what was held, when there are more than a command carries.
         */
        bool setPayload(const uint8_t* bytes, size_t size);

        /**
         * @brief The command's slot for @p action.
         *
         * The engine's actions first, then the game's in name order. An action past MAX_INPUT_ACTIONS has no slot, but the frame queries still answer it.
         *
         * @param action Action name.
         * @return Index into InputCommand::axis, or -1.
         */
        int indexOf(std::string_view action) const;

        /**
         * @brief A fingerprint of which action holds which command slot.
         *
         * Two ends with the same actions in a different order agree on actionCount() but misread each other's commands; this tells them apart.
         *
         * @return A hash of the slotted names in slot order.
         */
        uint64_t actionFingerprint() const { return m_fingerprint; }

        /**
         * @brief Whether the action is active this frame.
         *
         * The summed value decides, so W and S held together cancel. An action never listed warns once, by name, and reads as never pressed in every query.
         *
         * @param action Action name.
         * @return Whether its value reaches 0.5 either way; false if undefined.
         */
        bool held(std::string_view action) const;

        /**
         * @brief Whether it became active this frame, as held() reads it.
         *
         * @param action Action name.
         * @return True when active now and not the last frame, or let go and pressed again since.
         */
        bool pressed(std::string_view action) const;

        /**
         * @brief Whether it stopped being active this frame, as held() reads it.
         *
         * @param action Action name.
         * @return True when active the last frame and not now, or let go and pressed again since.
         */
        bool released(std::string_view action) const;

        /**
         * @brief The summed, clamped value of the action's bindings, -1..1.
         *
         * @param action Action name.
         * @return Its value this frame; 0 if undefined.
         */
        float axis(std::string_view action) const;

        /**
         * @brief Whether the action is active in @p command: the tick's answer.
         *
         * A fixed update reads these, as the frame queries drop a tap between ticks and repeat a press on every tick of a slow frame. An action with no slot reads as inactive.
         *
         * @param command The tick's, a peer's or a replayed one.
         * @param action Action name.
         * @return Whether it is down in that command.
         */
        bool held(const InputCommand& command, std::string_view action) const;

        /**
         * @brief Whether it became active since the previous command.
         *
         * @param command Command to read.
         * @param action Action name.
         * @return Whether the command carries a press edge for it.
         */
        bool pressed(const InputCommand& command, std::string_view action) const;

        /**
         * @brief Whether it stopped being active since the previous command.
         *
         * @param command Command to read.
         * @param action Action name.
         * @return Whether the command carries a release edge for it.
         */
        bool released(const InputCommand& command, std::string_view action) const;

        /**
         * @brief The action's value in @p command, -1..1.
         *
         * @param command Command to read.
         * @param action Action name.
         * @return 0 when the action has no command slot.
         */
        float axis(const InputCommand& command, std::string_view action) const;

        /**
         * @brief Whether the pointer was inside an area setPointerBlockers gave.
         *
         * @return As of the last update() or blockers given.
         */
        bool pointerOverUI() const { return m_pointerOverUI; }

        /**
         * @brief Where the pointer is this frame, in window pixels; Window::framebufferScale gives framebuffer pixels.
         *
         * @return Origin at the window's top left.
         */
        const glm::vec2& pointer() const { return m_pointer; }

        /**
         * @brief How far the pointer moved since the last frame, in window pixels.
         *
         * @return Zero on the first frame, with no window, and while the host's UI holds the pointer.
         */
        const glm::vec2& pointerDelta() const { return m_pointerDelta; }

        /**
         * @brief Wheel notches turned this frame for gameplay, positive away from the viewer.
         *
         * @return Zero while the pointer is over a blocking game UI element or the host's UI holds it.
         */
        float wheel() const { return m_wheel; }

        /**
         * @brief Wheel notches turned this frame, whatever is under the pointer.
         *
         * @return Zero only while the host's UI holds the pointer.
         */
        float uiWheel() const { return m_uiWheel; }

        /**
         * @brief The characters typed this frame, in order, as UTF-32, with layout, Shift and dead keys applied.
         *
         * Empty while the host's UI holds the keyboard. The keys still reach gameplay bound to them, so a text field belongs where the game does not listen.
         *
         * @return Valid until the next update().
         */
        std::u32string_view text() const { return m_text; }

        /**
         * @brief Whether @p key went down or repeated this frame, for editing keys, which act again at the repeat rate.
         *
         * @param key The key to ask about.
         * @return False while the host's UI holds the keyboard.
         */
        bool typed(Platform::Key key) const { return m_typed[static_cast<size_t>(key)]; }

        /**
         * @brief The key or mouse button that went down this frame, bound or not, for a rebinding screen.
         *
         * Keys before buttons, each in enum order, when several went down together; a device the host's UI holds says nothing.
         *
         * @return The press as a binding of scale one; none when there was none.
         */
        const std::optional<InputBinding>& struck() const { return m_struck; }

        /**
         * @brief The command the running fixed step uses.
         *
         * @return Zeroed before the first beginTick().
         */
        const InputCommand& command() const { return m_command; }

        /**
         * @brief How many command slots are in use; both ends of a session must agree on it.
         *
         * @return At most MAX_INPUT_ACTIONS.
         */
        uint32_t actionCount() const { return m_nextSlot; }

    private:
        static constexpr size_t KEYS    = static_cast<size_t>(Platform::Key::Count);
        static constexpr size_t BUTTONS = static_cast<size_t>(Platform::MouseButton::Count);

        /// By action name, with a transparent comparator, so a string_view lookup builds no string.
        template<typename T>
        using ByName = std::map<std::string, T, std::less<>>;

        struct Action {
            std::vector<InputBinding> bindings;
            std::vector<InputBinding> defaults;  ///< As defined; what a rebinding is measured from.

            float value     = 0.0f;   ///< This frame's.
            bool  active    = false;  ///< |value| past the threshold.
            bool  wasActive = false;  ///< The last frame's.
            bool  restruck  = false;  ///< Let go and pressed again between the two.
            int   slot      = -1;     ///< Index in an InputCommand, or -1 past the cap.
        };

        /**
         * @brief Who a press belongs to, decided on the frame it begins.
         */
        enum class PressOwner : uint8_t {
            Host,      ///< Reads as up for every action.
            UI,        ///< Reads as down for UI_CLICK alone.
            Gameplay,  ///< Reads as down for every action.
        };

        /**
         * @brief A key or button that is down, and whose press it is.
         */
        struct Press {
            InputControl control;
            PressOwner   owner;
        };

        /**
         * @brief Define or replace an action with its default bindings, the player's own put in their place.
         *
         * @param action   Action name.
         * @param bindings The controls feeding it by default.
         */
        void define(std::string_view action, std::vector<InputBinding> bindings);

        /**
         * @brief Empty the action table, then define InputActions' and the game's, so slots and the fingerprint start afresh.
         */
        void rebuildActions();

        /**
         * @brief The action a query names, or null, warned once a name when the game never listed it.
         *
         * @param action Action name.
         * @return Its entry, or nullptr.
         */
        const Action* queried(std::string_view action) const;

        /// Write the actions rebound away from their defaults to the player's file, if there is one.
        void writeBindings() const;

        /**
         * @brief The action, or null when it was never defined.
         *
         * @param action Action name.
         * @return Its entry, or nullptr.
         */
        const Action* find(std::string_view action) const;

        /**
         * @brief The entry for @p action, made empty if new.
         *
         * The one place a name becomes a stored string, so queries allocate nothing.
         *
         * @param action Action name.
         * @return Its entry.
         */
        Action& mutableAction(std::string_view action);

        /**
         * @brief Give @p entry a command slot if it has none and one is left.
         *
         * @param entry Action being defined or extended.
         * @param action Its name, for the warning at the cap.
         */
        void assignSlot(Action& entry, std::string_view action);

        /// Read the devices beside the actions: the pointer and its wheel, the text, the keys typed and the control struck.
        void readDevices(const Platform::InputState& input, bool pointerOurs, bool keyboardOurs);

        /// Sample each action from its bindings, latching its edges for the next command.
        void sampleActions(const Platform::InputState& input, bool pointerOurs, bool keyboardOurs);

        /**
         * @brief Whose press of @p control it is, recorded as @p claimant's on the frame it begins.
         *
         * Later frames read only that record; only the host taking the device makes the press the host's until let go.
         *
         * @param control  A key or button that is down.
         * @param claimant Who would take a press of it now: the host while it holds the device, else the game's UI while it would take it, else gameplay.
         * @return The press's owner.
         */
        PressOwner ownerOf(const InputControl& control, PressOwner claimant);

        /// Whether the pointer, where update() last saw it, is inside one of m_blockers.
        bool pointerInBlockers() const;

    private:
        ByName<Action>                    m_actions;
        ByName<std::vector<InputBinding>> m_saved;         ///< The player's own bindings, rebound or read, which define() puts in place.
        std::vector<InputAction>          m_gameActions;   ///< setActions', in name order.
        std::filesystem::path             m_bindingsFile;  ///< Empty for none.

        mutable std::set<std::string, std::less<>> m_unknownRead;  ///< Names read that no action has, each warned of once.

        glm::vec2 m_pointer{0.0f};       ///< Window pixels.
        glm::vec2 m_pointerDelta{0.0f};
        float     m_wheel   = 0.0f;      ///< Notches gameplay may act on.
        float     m_uiWheel = 0.0f;      ///< Every notch.

        std::u32string              m_text;
        std::bitset<KEYS>           m_typed;   ///< Keys pressed or repeated this frame.
        std::optional<InputBinding> m_struck;

        InputCommand m_command;                       ///< The current tick's.
        glm::quat    m_view{1.0f, 0.0f, 0.0f, 0.0f};  ///< Latched into every command beginTick builds.

        std::array<uint8_t, MAX_COMMAND_PAYLOAD> m_payload{};  ///< Latched too, m_payloadSize of it.
        uint8_t                                  m_payloadSize = 0;

        uint32_t m_pendingPressed  = 0;                   ///< Edges latched since the last command.
        uint32_t m_pendingReleased = 0;
        uint32_t m_nextSlot        = 0;
        uint64_t m_fingerprint     = FNV1A_OFFSET_BASIS;

        bool                   m_pointerOverUI = false;
        std::vector<glm::vec4> m_blockers;
        bool                   m_blockersKnown = false;  ///< Whether a UI has given them.

        std::vector<Press> m_presses;  ///< Every key and button down, with whose press it is, until released.
};

} // namespace Vkm::Engine
