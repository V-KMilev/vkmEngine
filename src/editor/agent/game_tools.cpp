#include "agent/game_tools.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "vkm_platform/input/input_state.h"

#include "actions/editor_commands.h"
#include "agent/agent_components.h"
#include "agent/scene_tools.h"
#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "input/input_binding.h"
#include "io/project/project.h"
#include "io/project/tick_rate.h"
#include "log_tail.h"
#include "session/play_session.h"
#include "session/project/build_controller.h"
#include "system/script/behavior_registry.h"

namespace Vkm::Engine::GameTools {

namespace {

constexpr float SECONDS      = 1.0f;   ///< Played when the agent does not say how many.
constexpr float MOST_SECONDS = 30.0f;  ///< Leaves the call time to load the game before.

std::string counted(size_t count, const char* what) {
    return std::to_string(count) + " " + what + (count == 1 ? "" : "s");
}

// What the agent has not read of the log, when any of it is wrong.
std::string logWords(LogTail& log) {
    while (log.poll()) {}
    const auto countOf = [&log](Log::Level level) { return log.counts()[static_cast<size_t>(level)]; };
    const size_t errors   = countOf(Log::Level::Error) + countOf(Log::Level::Fatal);
    const size_t warnings = countOf(Log::Level::Warning);
    if (errors + warnings == 0) return {};
    const std::string level = warnings > 0 ? "'Warning'" : "'Error'";
    return "Read 'log' with level " + level + ": it has " + counted(errors, "error") + " and " + counted(warnings, "warning") + " that you have not seen.\n";
}

void refuseWhilePlayed(const EditorCoreContext& ec) {
    if (ec.frame.chrome.hands) throw AgentRefusal("another agent plays the game right now. Try again in a moment.");
    if (ec.play.isPlaying() && !ec.frame.clock.isPaused()) throw AgentRefusal("the person plays the game right now. Try again once they have paused or stopped it.");
}

// What a call of `build` waits for.
struct Awaited {
    uint32_t before = 0;      ///< How many runs there were before the one it waits for.
    bool     paused = false;  ///< Whether the game was there and paused, as it is between two calls of `play`.
};

// Without the steps that went well, what CMake says of itself, and the compiler's command line, which is long and tells nothing.
std::string outputOf(const BuildController& build) {
    std::string out;
    bool command = false;
    for (const std::string& line : build.lines()) {
        const bool failed  = line.rfind("FAILED:", 0) == 0;
        const bool passing = line.rfind("-- ", 0) == 0 || buildProgressOf(line);
        if (!std::exchange(command, failed) && !failed && !passing) out += line + "\n";
    }
    return out;
}

AgentAnswer goesOn(const BuildController& build) {
    const std::optional<BuildProgress>& at = build.progress();
    const std::string step = at ? " It is at step " + std::to_string(at->done) + " of " + std::to_string(at->total) + "." : "";
    return {"The build still goes on." + step + " Call 'build' again to wait for it.\n"};
}

// The new code comes in as a change of the world.
AgentAnswer loaded(AgentCall& call, const Awaited& run) {
    const WorldChanges& changes = call.ec.state.shell.changes;
    if (changes.pending() != WorldChange::None) {
        if (call.isOver()) return {"The code is built, but the editor has not loaded it: it may wait for an answer of the person. Ask them.", true};
        return {{}, false, [run](AgentCall& next) { return loaded(next, run); }};
    }
    if (!call.ec.state.project.codeIn) return {"The code is built, but it could not be loaded. " + logWords(call.log), true};
    const std::string output = outputOf(call.build);
    std::string out = "The code is built and loaded. Its behaviors:";
    for (const std::string& name : BehaviorRegistry::names()) out += " " + name;
    out += "\n" + logWords(call.log);
    // New code begins the game again.
    if (run.paused && call.ec.play.isPlaying()) {
        pause(call.ec);
        out += "The game began again with it, and is paused.\n";
    }
    if (output.find("warning:") != std::string::npos) out += "The compiler warns:\n" + output;
    return {out};
}

AgentAnswer built(AgentCall& call, const Awaited& run) {
    const BuildController& build = call.build;
    if (build.runs() == run.before || build.isBusy()) {
        if (call.isOver()) return goesOn(build);
        return {{}, false, [run](AgentCall& next) { return built(next, run); }};
    }
    if (build.status() == BuildController::Status::Stopped) return {"The person stopped the build.", true};
    if (build.status() == BuildController::Status::Failed)  return {"The code does not build:\n" + outputOf(build), true};
    // In the next frame the editor sees that there is new code.
    return {{}, false, [run](AgentCall& next) { return loaded(next, run); }};
}

AgentAnswer begun(AgentCall& call) {
    // New code begins the game again.
    refuseWhilePlayed(call.ec);
    const Awaited run{call.build.runs(), call.ec.play.isPlaying() && call.ec.frame.clock.isPaused()};
    if (!buildQuietly(call.ec)) throw AgentRefusal("this engine has no 'vkm' beside it to build with");
    return built(call, run);
}

// The build that goes on may have read a file before the agent wrote it, so the agent gets one of its own after that.
AgentAnswer begunAfter(AgentCall& call) {
    if (call.build.isBusy()) return call.isOver() ? goesOn(call.build) : AgentAnswer{{}, false, begunAfter};
    if (call.build.status() == BuildController::Status::Stopped) return {"The person stopped the build.", true};
    return begun(call);
}

} // namespace

void pause(EditorCoreContext& ec) {
    if (!ec.play.isPlaying()) return;
    if (!ec.frame.clock.isPaused()) ec.play.togglePause(ec.frame);
    ec.frame.input.discardPendingEdges();
}

AgentAnswer build(AgentCall& call, const BuildArguments&) {
    if (!call.build.isBusy()) return begun(call);
    if (call.build.command().rfind("vkm build", 0) != 0) {
        throw AgentRefusal("'" + call.build.command() + "' is running for the person. Try again once it has ended.");
    }
    return begunAfter(call);
}

namespace {

// The keys, the buttons and the pointer that the game reads in place of the person's, for as long as this lives.
class Hands {
    public:
        Hands(HostChrome& chrome, const glm::vec2& at)
            : m_chrome(chrome)
        {
            m_device.warpTo(at.x, at.y);
            m_chrome.hands = &m_device;
        }
        ~Hands() { m_chrome.hands = nullptr; }

        Hands(const Hands& other) = delete;
        Hands& operator=(const Hands& other) = delete;

        Hands(Hands && other) = delete;
        Hands& operator=(Hands && other) = delete;

    public:
        void press(const std::vector<InputControl>& controls, bool down) {
            for (const InputControl& control : controls) {
                if (const auto* key = std::get_if<Platform::Key>(&control)) m_device.setKey(*key, down);
                else m_device.setButton(std::get<Platform::MouseButton>(control), down);
            }
        }

        void moveTo(const glm::vec2& at) { m_device.moveTo(at.x, at.y); }

    private:
        HostChrome&          m_chrome;
        Platform::InputState m_device;
};

// What an agent does at the game in one call.
struct Turn {
    std::optional<Hands>      hands;            ///< Never empty.
    std::vector<InputControl> held;
    glm::vec2                 from{0.0f};       ///< Where the pointer stands at first, in window pixels.
    glm::vec2                 way{0.0f};        ///< How far it moves until the end.
    float                     seconds = 0.0f;
    float                     played  = 0.0f;
    bool                      pressed = false;  ///< Whether `held` went down yet.
    std::optional<uint32_t>   letGo;            ///< The tick at which `held` went up again.
};

std::string actionsOf(const FrameContext& frame) {
    std::string out;
    for (const InputAction& action : frame.project.actions) {
        out += "\n  " + action.name + ":";
        for (const InputBinding& binding : frame.input.bindings(action.name)) out += " '" + bindingName(binding) + "'";
    }
    return out;
}

std::vector<InputControl> controlsNamed(const std::vector<std::string>& names, const FrameContext& frame) {
    std::vector<InputControl> controls;
    for (const std::string& name : names) {
        const std::optional<InputBinding> binding = bindingNamed(name);
        if (!binding) throw AgentRefusal("no key and no mouse button is called '" + name + "'. The game's actions and what they are bound to:" + actionsOf(frame));
        controls.push_back(binding->control);
    }
    return controls;
}

bool isOnScreen(const UIElement& part) {
    return part.screenRect.size.x > 0.0f && part.screenRect.size.y > 0.0f;
}

std::string screenWords(const Scene& scene) {
    std::string out;
    scene.forEach<UIText, UIElement>([&](EntityId id, const UIText& text, const UIElement& part) {
        if (!isOnScreen(part) || text.text.empty()) return;
        std::string words = text.text;
        std::replace(words.begin(), words.end(), '\n', ' ');
        out += "  " + std::to_string(id.slot()) + " " + words + "\n";
    });
    return out.empty() ? "No words are on the game's screen.\n" : "On the game's screen, each with its number:\n" + out;
}

// In window pixels.
glm::vec2 middleOf(const FrameContext& frame, const std::optional<uint32_t>& part) {
    const HostChrome::ViewportRect view = frame.chrome.viewportIn(frame.window.get());
    const float scale = frame.framebufferScale();
    glm::vec2 middle = 0.5f * glm::vec2(view.width, view.height);
    if (part) {
        const UIElement* element = frame.scene.tryGet<UIElement>(entityNumbered(frame.scene, *part));
        if (!element || !isOnScreen(*element)) {
            throw AgentRefusal("entity " + std::to_string(*part) + " is not on the game's screen. " + screenWords(frame.scene));
        }
        middle = element->screenRect.pos + 0.5f * element->screenRect.size;
    }
    return (glm::vec2(view.x, view.y) + middle) / (scale > 0.0f ? scale : 1.0f);
}

AgentAnswer report(AgentCall& call, const Turn& turn, const char* how) {
    char played[48];
    std::snprintf(played, sizeof(played), "Played %.2f seconds. ", turn.played);
    return {std::string(played) + how + "\n" + SceneTools::viewWords(call.ec) + screenWords(call.ec.world()) + logWords(call.log)};
}

// Returns true once the keys are up again and the game has seen it.
bool act(Turn& turn, const Clock& clock) {
    if (!turn.letGo) {
        // A frame after the pointer, so that a click lands where it points.
        if (!std::exchange(turn.pressed, true)) {
            turn.hands->press(turn.held, true);
            return false;
        }
        turn.played += std::min(clock.deltaTime(), Config::MAX_FRAME_ACCUMULATOR);
        const float share = turn.seconds > 0.0f ? std::min(turn.played / turn.seconds, 1.0f) : 1.0f;
        turn.hands->moveTo(turn.from + turn.way * share);
        if (share < 1.0f) return false;
        turn.hands->press(turn.held, false);
        turn.letGo = clock.tick();
        return false;
    }
    // None comes while a menu of the game stops the world.
    return clock.tick() != *turn.letGo || clock.isStopped();
}

AgentAnswer playedOn(AgentCall& call, const std::shared_ptr<Turn>& turn) {
    EditorCoreContext& ec = call.ec;
    const Clock& clock    = ec.frame.clock;
    // The game may open another scene, begin again or end.
    const bool changes = ec.state.shell.changes.pending() != WorldChange::None;
    if (!changes && !ec.play.isPlaying()) return {"The game has ended: the person stopped it, or it quit by itself. The scene is as it was before.\n" + logWords(call.log)};
    if (!changes && clock.isPaused()) return report(call, *turn, "Then the person paused it.");

    // A click may have asked for another scene, and then the answer tells of that one.
    const bool asked = turn->letGo && ec.frame.sceneChange.replacing();
    const bool loads = changes || asked || clock.isWorldWaiting();
    if (!call.isOver()) {
        if (loads || !act(*turn, clock)) return {{}, false, [turn](AgentCall& next) { return playedOn(next, turn); }};
        pause(ec);
        return report(call, *turn, "It is paused now, until you play again.");
    }
    pause(ec);
    return report(call, *turn, loads ? "The rest of the time it loaded, and is paused now. Play again to go on." : "It runs slower than it should, and is paused now.");
}

AgentAnswer stopped(AgentCall& call) {
    if (call.ec.state.shell.changes.pending() != WorldChange::None && !call.isOver()) return {{}, false, stopped};
    if (call.ec.play.isPlaying()) return {"The game was not stopped. Ask the person.", true};
    return {"The game is stopped, and the scene is as it was before.\n"};
}

} // namespace

AgentAnswer play(AgentCall& call, const PlayArguments& given) {
    EditorCoreContext& ec = call.ec;
    letPersonFinish(ec);
    refuseWhilePlayed(ec);
    if (given.stop.value_or(false)) {
        if (!ec.play.isPlaying()) throw AgentRefusal("the game does not play");
        runCommand(ec, EditorCommand::StopPlay);
        return stopped(call);
    }
    if (given.point && !ec.play.isPlaying()) throw AgentRefusal("the game does not play yet, so nothing is on its screen. Play it first without 'point'.");
    // The game's screen is laid out only in its own view, in the next frame.
    if (ec.play.isEjected()) {
        ec.play.setEjected(false);
        return {{}, false, [given](AgentCall& next) { return play(next, given); }};
    }

    const auto turn = std::make_shared<Turn>();
    turn->held    = controlsNamed(given.hold.value_or(std::vector<std::string>{}), ec.frame);
    turn->from    = middleOf(ec.frame, given.point);
    turn->way     = given.mouse.value_or(glm::vec2(0.0f));
    turn->seconds = std::clamp(given.seconds.value_or(SECONDS), 0.0f, MOST_SECONDS);
    turn->hands.emplace(ec.frame.chrome, turn->from);
    ec.play.play(ec.frame, ec.state);
    return {{}, false, [turn](AgentCall& next) { return playedOn(next, turn); }};
}

} // namespace Vkm::Engine::GameTools
