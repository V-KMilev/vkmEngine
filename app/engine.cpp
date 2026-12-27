#define VKM_LOG_CATEGORY "CORE"

#include "engine.h"

#include <algorithm>
#include <chrono>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"

#include "base/profiler.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/render/camera.h"
#include "core/frame/present_timer.h"
#include "core/frame/tick_hold.h"
#include "core/frame_work.h"
#include "core/project_boot.h"
#include "core/services.h"
#include "debug/draw/debug_draw.h"
#include "system/animation/animation_system.h"
#include "system/physics/character_controller_system.h"
#include "system/physics/drawn_ahead.h"
#include "system/ui/ui_system.h"

namespace Vkm::Engine {

namespace {

constexpr const char* STAGE_NAMES[] = {"Input", "Simulation", "Transform", "Visibility", "Render", "Editor"};
static_assert(
    sizeof(STAGE_NAMES) / sizeof(STAGE_NAMES[0]) == static_cast<size_t>(SystemStage::Count),
    "STAGE_NAMES must stay in sync with SystemStage"
);

#if VKM_SHIPPING
constexpr bool SHOWS_DEBUG_DRAWING = false;
#else
constexpr bool SHOWS_DEBUG_DRAWING = true;
#endif

} // namespace

struct Engine::Parts {
    Services               services;
    DebugDraw              debug;     ///< What FrameContext::debug points to in a host that shows frames.
    DrawnAhead             drawnAhead;
    std::vector<DrawnPose> animated;  ///< What the Animations and the CharacterEyes move, for drawnAhead.
};

Engine::Engine()
    : m_parts(std::make_unique<Parts>())
    , m_frame(m_parts->services)
{
    m_spawnLane.add({*this, &Engine::nextSpawn, &Engine::buildSpawn}, 0, "Net/Spawns");
}

Engine::~Engine() {
    // For a host that stops after runUntil().
    if (m_session == Session::Running) end();
}

void Engine::open(const Project& project) {
    openProject(m_frame, project);
}

Platform::Window& Engine::openWindow(
    const std::string& title,
    Platform::WindowMode mode,
    std::unique_ptr<Platform::WindowSurface> surface
) {
    m_frame.window = std::make_unique<Platform::Window>(title, mode, std::move(surface));
    return *m_frame.window;
}

void Engine::run() {
    if (!begin()) return;
    while (frame()) {}
    end();
}

bool Engine::runUntil(const std::function<bool()>& done) {
    if (!begin()) return false;
    while (!done()) {
        if (!frame()) return false;
    }
    return true;
}

bool Engine::begin() {
    if (!VKM_GUARD(m_session != Session::Ended, "this Engine's session has ended, and an Engine runs one")) return false;
    if (m_session == Session::Running) return true;
    m_session = Session::Running;

    // Where this is null, behaviors get DebugDraw::inert().
    m_frame.debug = SHOWS_DEBUG_DRAWING && m_frame.window ? &m_parts->debug : nullptr;

    // The window's events are taken once here, so that the desktop does not mark it as hung during a long start.
    if (m_frame.window) m_frame.window->pump(m_frame.device);

    // Before the first frame, so that the time it takes is in no frame's delta.
    initSystems(m_frame);

    LOG_DEBUG("Entering main loop");
    return true;
}

bool Engine::frame() {
    if (Platform::stopRequested() || m_frame.ending) return false;
    pauseForMenus(m_frame);
    m_frame.clock.beginFrame();
    m_frame.clearProducts();

    readInputs();
    replayTicks();
    runTicks();
    runFrameStages();

    // After the stages, so that every stage of a frame sees the same world.
    m_frame.sceneChange.update(m_frame);
    m_frame.work.run(m_spawnLane);
    // After the ticks, so that the snapshot is not a frame old.
    m_frame.net.send(m_frame.scene, m_frame.clock.tick());
    m_parts->debug.endFrame();
    present();
    m_frame.device.endFrame();
    // Last, so that the list has every error of this frame.
    m_frame.errors.collect();

    PROFILE_FRAME_MARK();
    return true;
}

void Engine::readInputs() {
    if (Platform::Window* window = m_frame.window.get()) {
        window->poll(m_frame.device);
        const int rate = window->refreshRate();
        m_frame.refresh = rate > 0 ? 1.0f / static_cast<float>(rate) : 0.0f;
        if (window->closeClicked() && !m_frame.chrome.answersClose) m_frame.ending = true;
        // Between frames, because the desktop may switch the display mode for it.
        showWindow(*window, m_frame.pacer, m_frame.player.consumeWindowRequest());
    }

    // In wall time, because a paused game must also notice that a peer is gone.
    m_frame.net.advance(m_frame.clock.deltaTime());
    m_frame.net.receive(m_frame.scene, m_frame.resources);
    // The player gets a seat before anything in the world starts, but not while the host holds the world, as while it is edited.
    if (m_frame.clock.isPlayed()) {
        m_frame.net.seatOfflinePlayer(m_frame.scene, m_frame.resources);
    }
    m_frame.net.deliver(m_frame.scene, m_frame.events);
    m_frame.clock.setPacing(m_frame.net.pacing());
    // Before the ticks, so that the local character collides with the other bodies where they are shown.
    m_frame.net.interpolate(m_frame.scene, m_frame.clock.deltaTime());

    // The input is read once, so that everybody who reads it in this frame sees the same.
    const HostChrome& chrome = m_frame.chrome;
    m_frame.input.update(chrome.hands ? *chrome.hands : m_frame.device, chrome.capturePointer, chrome.captureKeyboard);
    if (chrome.hands) chrome.hands->endFrame();

    // The direction in which the player looked in the last frame. A tick steers by the view that the player saw when giving the input (BehaviorBase::alongView).
    const EntityId eye = m_frame.camera.of(m_frame.scene);
    if (const Transform* pose = m_frame.scene.tryGet<Transform>(eye)) {
        m_frame.input.setView(resolvedWorldRotation(m_frame.scene, eye, *pose));
    }
}

void Engine::replayTicks() {
    // A replay delivers no events and does not call InputMap::beginTick (docs/net/inside.md, "Replay"). These ticks were already drawn the first time.
    m_parts->debug.setMuted(true);
    for (const InputCommand& command : m_frame.net.replayCommands()) {
        PROFILE_SCOPE("Replay");
        m_frame.net.beginReplayTick(m_frame.scene, command);
        for (auto& stage : m_systemsByStage) {
            for (auto& system : stage) {
                if (system->isReplayed()) system->fixedUpdate(m_frame);
            }
        }
        m_frame.net.endTick(m_frame.scene, command.tick);
    }
    m_frame.net.endReplay(m_frame.scene);
    m_parts->debug.setMuted(false);
}

std::optional<FrameJob::Piece> Engine::nextSpawn() {
    if (!m_frame.net.spawnWaits(m_frame.scene)) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t Engine::buildSpawn(uint64_t) {
    m_frame.net.buildSpawn(m_frame.scene, m_frame.resources);
    return 1;
}

void Engine::runTicks() {
    readyTick();

    bool ticked = false;
    while (m_frame.clock.consumeFixedStep()) {
        PROFILE_SCOPE("FixedUpdate");
        ticked = true;
        m_parts->debug.beginTick();
        m_frame.input.beginTick(m_frame.clock.tick(), m_frame.cursor.menu);
        m_frame.net.beginTick(m_frame.clock.tick(), m_frame.input.command(), m_frame.clock.ticksToFrame());
        runStages(&System::fixedUpdate);

        // Kept, so that it can be compared with the server's answer.
        m_frame.net.endTick(m_frame.scene, m_frame.clock.tick());
        m_parts->debug.endTick();

        // The next tick must see the ground that this tick dug, and wait for the mesh of a collider or a water that it made.
        readyTick();
    }

    // A press made while the world stands still is not meant for it.
    if (!ticked && m_frame.clock.isSimulationStill()) m_frame.input.discardPendingEdges();
}

void Engine::readyTick() {
    PROFILE_SCOPE("ReadyTick");
    buildColliderTriangles(m_frame.scene, m_frame.resources);

    // See docs/core/frame.md, "The fixed step".
    const bool awaited = ticksWait(m_frame.scene, m_frame.resources);
    const bool unseen  = m_frame.readiness.compiling() || m_frame.sceneChange.waitsToBeSeen();
    m_frame.clock.setWorldWaiting(awaited || (unseen && m_frame.net.isOffline()));
}

void Engine::runFrameStages() {
    // A correction from the server is shown over several frames. What is left of it is in the scene only during this function, so that no tick starts from it.
    const NetSession::Drawn drawn(m_frame.net, m_frame.scene, m_frame.clock.deltaTime());

    const float ahead = m_frame.window ? m_frame.clock.secondsPastTick() : 0.0f;
    AnimationSystem::gatherDrawnPoses(m_frame.scene, m_frame.net, ahead, m_parts->animated);
    CharacterControllerSystem::gatherDrawnEyes(m_frame.scene, ahead, m_parts->animated);
    m_parts->drawnAhead.carry(m_frame.scene, m_frame.net, ahead, m_frame.clock.fixedStep(), m_parts->animated);
    runStages(&System::update);
    m_parts->drawnAhead.putBack(m_frame.scene);
}

void Engine::runStages(void (System::*step)(FrameContext&)) {
    for (size_t s = 0; s < m_systemsByStage.size(); ++s) {
        PROFILE_SCOPE_NAMED(STAGE_NAMES[s]);

        // Once in each tick, or the frame rate would decide how many ticks late a behavior reacts. The frame's own pass delivers what was queued since.
        if (s == static_cast<size_t>(SystemStage::Simulation)) m_frame.events.flush();
        // By now the splash and the loading screen have said whether they hide the frame, and no stage has run such work yet.
        if (step == &System::update && s == static_cast<size_t>(SystemStage::Transform)) {
            const bool covered = m_frame.sceneChange.covered();
            // A game that draws more frames than the display shows would otherwise do more of such work a second, and each frame would last the longer by it.
            const float lasts = covered ? m_frame.refresh : std::min(m_frame.refresh, m_frame.clock.deltaTime());
            m_frame.work.beginFrame(m_frame.clock.frameBegan(), lasts, covered);
        }

        for (auto& system : m_systemsByStage[s]) (system.get()->*step)(m_frame);
    }
}

void Engine::present() {
    const auto began = std::chrono::steady_clock::now();
    m_frame.times.worked = std::chrono::duration<double>(began - m_frame.clock.frameBegan()).count();
    PresentTimer* presents = m_frame.presents;
    if (presents) presents->drawn();
    // All frames behind the loading screen get the same length, so that it moves evenly. A frame cap does not hold them, because the load would take longer.
    const bool behindLoading = m_frame.loading && m_frame.work.covered();
    if (behindLoading) {
        PROFILE_SCOPE("CoverRest");
        m_frame.pacer.sleepUntil(m_frame.work.until());
    }
    if (Platform::Window* window = m_frame.window.get()) {
        window->setCursorMode(m_frame.chrome.hands ? Platform::CursorMode::Normal : m_frame.cursor.shown());

        // The CPU waits here for a slower GPU or for the display (vsync).
        PROFILE_SCOPE("SwapBuffers");
        window->present();
        if (presents) presents->presented(m_frame.clock.frameBegan(), window->vsync(), m_frame.refresh);
    }
    if (!behindLoading) {
        // A zone of its own, so that the wait for a frame cap does not look like a wait for the display.
        PROFILE_SCOPE("FrameLimiter");
        if (m_frame.window && m_frame.window->isMinimized()) {
            // The swap of a minimized window waits for nothing.
            const std::chrono::duration<double> refresh(m_frame.refresh > 0.0f ? m_frame.refresh : FrameWork::DEFAULT_REFRESH);
            m_frame.pacer.sleepUntil(m_frame.clock.frameBegan() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(refresh));
        }
        m_frame.pacer.wait();
    }
    m_frame.times.waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

void Engine::end() {
    if (m_session != Session::Running) return;
    m_session = Session::Ended;

    // Also with a press held, which a frame would wait for.
    m_frame.player.save();
    // The peers are told, so that they free the seat now and not after a timeout.
    m_frame.net.close();

    if (Platform::stopRequested()) {
        LOG_INFO("Interrupted - shutting down");
    }
    LOG_DEBUG("Main loop exited, running shutdown");

    shutdownSystems(m_frame);
}

void Engine::initSystems(FrameContext& ctx) {
    PROFILE_SCOPE("Engine::initSystems");

    size_t totalSystems = 0;
    for (auto& stage : m_systemsByStage) {
        for (auto& system : stage) {
            system->init(ctx);
            ++totalSystems;
        }
    }
    LOG_INFO("Initialized %zu system(s) across %zu stage(s)", totalSystems, m_systemsByStage.size());
}

void Engine::shutdownSystems(FrameContext& ctx) {
    LOG_DEBUG("Shutting down systems (reverse registration order)");
    for (auto stageIt = m_systemsByStage.rbegin(); stageIt != m_systemsByStage.rend(); ++stageIt) {
        for (auto it = stageIt->rbegin(); it != stageIt->rend(); ++it) {
            (*it)->shutdown(ctx);
        }
    }
}

} // namespace Vkm::Engine
