#define VKM_LOG_CATEGORY "CORE"

#include "engine.h"

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"

#include "base/profiler.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/render/camera.h"
#include "core/frame/seconds_past_tick.h"
#include "core/frame/tick_hold.h"
#include "core/project_boot.h"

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

Engine::Engine() {
    m_spawnLane.add(m_spawns, 0, "Net/Spawns");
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
    m_services.window = std::make_unique<Platform::Window>(title, mode, std::move(surface));
    return *m_services.window;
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
    m_frame.debug = SHOWS_DEBUG_DRAWING && m_services.window ? &m_debug : nullptr;

    // The window's events are taken once here, so that the desktop does not mark it as hung during a long start.
    if (m_services.window) m_services.window->pump(m_services.device);

    // Before the first frame, so that the time it takes is in no frame's delta.
    initSystems(m_frame);

    LOG_DEBUG("Entering main loop");
    return true;
}

bool Engine::frame() {
    if (Platform::stopRequested() || m_services.ending) return false;
    m_services.clock.beginFrame();
    m_frame.clearProducts();

    readInputs();
    replayTicks();
    runTicks();
    runFrameStages();

    // After the stages, so that every stage of a frame sees the same world.
    m_services.sceneChange.update(m_frame);
    m_services.work.run(m_spawnLane);
    // After the ticks, so that the snapshot is not a frame old.
    m_services.net.send(m_services.scene, m_services.clock.tick());
    m_debug.endFrame();
    present();
    m_services.device.endFrame();
    // Last, so that the list has every error of this frame.
    m_services.errors.collect();

    PROFILE_FRAME_MARK();
    return true;
}

void Engine::readInputs() {
    Platform::Window* window = m_services.window.get();
    if (window) {
        window->poll(m_services.device);
        const int rate = window->refreshRate();
        m_services.refresh = rate > 0 ? 1.0f / static_cast<float>(rate) : 0.0f;
    }
    if (window && window->closeClicked() && !m_services.chrome.answersClose) m_services.ending = true;
    // Between frames, because the desktop may switch the display mode for it.
    showWindow(window, m_services.pacer, m_services.graphics.consumeWindowRequest());

    // In wall time, because a paused game must also notice that a peer is gone.
    m_services.net.advance(m_services.clock.deltaTime());
    m_services.net.receive(m_services.scene, m_services.resources);
    // The player gets a seat before anything in the world starts, but not while the host holds the world, as while it is edited.
    if (m_services.clock.isPlayed()) {
        m_services.net.seatOfflinePlayer(m_services.scene, m_services.resources);
    }
    m_services.net.deliver(m_services.events);
    m_services.clock.setPacing(m_services.net.pacing());
    // Before the ticks, so that the local character collides with the other bodies where they are shown.
    m_services.net.interpolate(m_services.scene, m_services.clock.deltaTime());

    // The input is read once, so that everybody who reads it in this frame sees the same.
    const HostChrome& chrome = m_services.chrome;
    m_services.input.update(m_services.device, chrome.capturePointer, chrome.captureKeyboard);

    // The direction in which the player looked in the last frame. A tick steers by the view that the player saw when giving the input (BehaviorBase::alongView).
    const EntityId eye = m_services.camera.of(m_services.scene);
    if (const Transform* pose = m_services.scene.tryGet<Transform>(eye)) {
        m_services.input.setView(resolvedWorldRotation(m_services.scene, eye, *pose));
    }
}

void Engine::replayTicks() {
    // A replay delivers no events and does not call InputMap::beginTick (docs/net/inside.md, "Replay"). These ticks were already drawn the first time.
    m_debug.setMuted(true);
    for (const InputCommand& command : m_services.net.replayCommands()) {
        PROFILE_SCOPE("Replay");
        m_services.net.beginReplayTick(command);
        for (auto& stage : m_systemsByStage) {
            for (auto& system : stage) {
                if (system->isReplayed()) system->fixedUpdate(m_frame);
            }
        }
        m_services.net.endTick(m_services.scene, command.tick);
    }
    m_services.net.endReplay(m_services.scene);
    m_debug.setMuted(false);
}

std::optional<FrameJob::Piece> Engine::nextSpawn() {
    if (!m_services.net.spawnWaits(m_services.scene)) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t Engine::buildSpawn(uint64_t) {
    m_services.net.buildSpawn(m_services.scene, m_services.resources);
    return 1;
}

void Engine::runTicks() {
    readyTick();

    bool ticked = false;
    while (m_services.clock.consumeFixedStep()) {
        PROFILE_SCOPE("FixedUpdate");
        ticked = true;
        m_debug.beginTick();
        m_services.input.beginTick(m_services.clock.tick());
        m_services.net.beginTick(m_services.clock.tick(), m_services.input.command());
        runStages(&System::fixedUpdate);

        // Kept, so that it can be compared with the server's answer.
        m_services.net.endTick(m_services.scene, m_services.clock.tick());
        m_debug.endTick();

        // The next tick must see the ground that this tick dug, and wait for the mesh of a collider or a water that it made.
        readyTick();
    }

    // A press made while the world stands still is not meant for it.
    if (!ticked && m_services.clock.isSimulationStill()) m_services.input.discardPendingEdges();
}

void Engine::readyTick() {
    PROFILE_SCOPE("ReadyTick");
    buildColliderTriangles(m_services.scene, m_services.resources);

    // See docs/core/frame.md, "The fixed step".
    const bool awaited = ticksWait(m_services.scene, m_services.resources);
    const bool unseen  = m_services.readiness.compiling() && m_services.net.isOffline();
    m_services.clock.setWorldWaiting(awaited || unseen);
}

void Engine::runFrameStages() {
    // A correction from the server is shown over several frames. What is left of it is in the scene only during this function, so that no tick starts from it.
    const NetSession::Drawn drawn(m_services.net, m_services.scene, m_services.clock.deltaTime());

    const float ahead = secondsPastTick(m_services.clock, m_services.window != nullptr);
    m_drawnAhead.carry(m_services.scene, m_services.net, ahead, m_services.clock.fixedStep());
    runStages(&System::update);
    m_drawnAhead.putBack(m_services.scene);
}

void Engine::runStages(void (System::*step)(FrameContext&)) {
    for (size_t s = 0; s < m_systemsByStage.size(); ++s) {
        PROFILE_SCOPE_NAMED(STAGE_NAMES[s]);

        // Once in each tick, or the frame rate would decide how many ticks late a behavior reacts. The frame's own pass delivers what was queued since.
        if (s == static_cast<size_t>(SystemStage::Simulation)) m_services.events.flush();
        // By now the splash and the loading screen have said whether they hide the frame, and no stage has run such work yet.
        if (step == &System::update && s == static_cast<size_t>(SystemStage::Transform)) {
            const bool covered = m_services.sceneChange.covered();
            m_services.work.beginFrame(m_services.clock.frameBegan(), m_services.refresh, covered);
        }

        for (auto& system : m_systemsByStage[s]) (system.get()->*step)(m_frame);
    }
}

void Engine::present() {
    // All frames behind the loading screen get the same length, so that it moves evenly.
    if (m_frame.loading && m_services.work.covered()) {
        PROFILE_SCOPE("CoverRest");
        m_services.pacer.sleepUntil(m_services.work.until());
    }
    if (Platform::Window* window = m_services.window.get()) {
        window->setCursorMode(m_services.cursor.shown());

        // The CPU waits here for a slower GPU or for the display (vsync).
        PROFILE_SCOPE("SwapBuffers");
        window->present();
    }
    // A zone of its own, so that the wait for a frame cap does not look like a wait for the display.
    PROFILE_SCOPE("FrameLimiter");
    m_services.pacer.wait();
}

void Engine::end() {
    if (m_session != Session::Running) return;
    m_session = Session::Ended;

    // The peers are told, so that they free the seat now and not after a timeout.
    m_services.net.close();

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
