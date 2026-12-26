#define VKM_LOG_CATEGORY "IO"

#include "core/frame/arrival/scene_change.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/terrain_frame.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "ecs/scene.h"
#include "io/project/roots.h"
#include "io/scene/scene_load.h"
#include "net/net_session.h"

namespace Vkm::Engine {

namespace {

constexpr Arrival::Stage STEPS[] = {
    Arrival::Stage::Programs,  // Programs
    Arrival::Stage::Assets,    // Begun
    Arrival::Stage::Assets,    // Loads
    Arrival::Stage::Assets,    // Terrain
    Arrival::Stage::Assets,    // Uploads
    Arrival::Stage::Lighting,  // Sky
    Arrival::Stage::Lighting,  // StandIns
    Arrival::Stage::Lighting,  // Gathered
    Arrival::Stage::Lighting,  // Objects
    Arrival::Stage::Lighting,  // Warming
    Arrival::Stage::Lighting   // Captures
};  ///< The step the screen shows for each stage of ArrivalStages, in Arrival::Stage's order.
static_assert(std::size(STEPS) == static_cast<size_t>(ArrivalStages::Stage::Over));

} // namespace

SceneChange::SceneChange() {
    m_lane.add({*this, &SceneChange::nextStep, &SceneChange::buildStep}, 0, "SceneChange/Build");
}

SceneChange::~SceneChange() = default;

void SceneChange::load(std::string scenePath, uint64_t world) {
    if (!hasFailed(scenePath, world)) open(std::move(scenePath), world, {});
}

void SceneChange::open(std::string scenePath, uint64_t world, Opened opened) {
    if (scenePath.empty()) {
        if (!hasFailed(scenePath, world)) {
            LOG_ERROR("A scene was asked for by no name, as by a scene field left empty; staying in the current one");
            noteFailed(scenePath, world);
        }
        putAside(std::move(opened), OpenEnd::Failed);
        return;
    }
    Request& request = requestFrom(world);
    request.path = std::move(scenePath);
    putAside(std::exchange(request.opened, std::move(opened)), OpenEnd::GivenUp);
}

bool SceneChange::hasFailed(const std::string& scenePath, uint64_t world) const {
    if (m_failed.world != world || m_failed.scenes.empty()) return false;
    const std::filesystem::path file = Roots::resolveProjectPath(scenePath);
    return std::find(m_failed.scenes.begin(), m_failed.scenes.end(), file) != m_failed.scenes.end();
}

void SceneChange::noteFailed(const std::string& scenePath, uint64_t world) {
    if (m_failed.world != world) m_failed = Failed{world, {}};
    m_failed.scenes.push_back(Roots::resolveProjectPath(scenePath));
}

void SceneChange::restart(uint64_t world) {
    requestFrom(world).restart = true;
}

SceneChange::Request& SceneChange::requestFrom(uint64_t world) {
    if (m_request.world != world) {
        putAside(std::move(m_request.opened), OpenEnd::GivenUp);
        m_request       = Request{};
        m_request.world = world;
    }
    return m_request;
}

void SceneChange::putAside(Opened&& opened, OpenEnd end) {
    if (opened) m_ended.emplace_back(std::move(opened), end);
}

void SceneChange::coverUntilReady() {
    m_arriving = Arriving::inPlace(std::nullopt);
}

const std::string& SceneChange::arrivingScene() const {
    if (!m_request.path.empty()) return m_request.path;
    if (m_loading) return m_loading->path;
    return m_arriving.scene;
}

SceneChange::Arriving SceneChange::Arriving::inPlace(std::optional<uint64_t> epoch) {
    Arriving arriving;
    arriving.arrival = EXPECTED;
    arriving.world   = epoch;
    return arriving;
}

void SceneChange::setRestartHandler(std::function<void()> restart) {
    m_restartHandler = std::move(restart);
}

void SceneChange::setQuitHandler(std::function<void()> quit) {
    m_quitHandler = std::move(quit);
}

void SceneChange::update(FrameContext& ctx) {
    change(ctx);
    watchSeen(ctx);
}

double SceneChange::playTime(const FrameContext& ctx) const {
    if (ctx.scene.epoch() != m_sight.world) return 0.0;
    if (!m_sight.seen && (covered() || !ctx.clock.isWorldPlayed())) return 0.0;
    // As the world begins to wait for its assets, the clock goes back by the part of a step it had.
    return std::max(0.0, ctx.clock.simTime() - m_sight.from);
}

void SceneChange::watchSeen(const FrameContext& ctx) {
    const double now = ctx.clock.simTime();
    if (ctx.scene.epoch() != m_sight.world) m_sight = Sight{ctx.scene.epoch(), now, false};
    if (m_sight.seen) return;
    m_sight.seen = !covered() && ctx.clock.isWorldPlayed();
    if (!m_sight.seen) m_sight.from = now;
}

void SceneChange::change(FrameContext& ctx) {
    // What a game asked in the frame it quits goes with it.
    if (std::exchange(m_quitRequested, false)) {
        putAside(std::exchange(m_request, Request{}).opened, OpenEnd::GivenUp);
        if (m_quitHandler) m_quitHandler();
        else               ctx.ending = true;
        if (ctx.ending) return;
    }

    NextLoad next = nextLoad(ctx);
    for (const auto& [opened, end] : std::exchange(m_ended, {})) opened(ctx, end);
    if (!next.path.empty()) startLoad(ctx, std::move(next));

    if (m_loading && bringLoad(ctx) && finish(ctx)) return;
    if (replacing()) return;
    if (m_arriving.arrival.waiting()) {
        advance(ctx);
        publish();
    }
}

bool SceneChange::bringLoad(FrameContext& ctx) {
    if (!ctx.loading) return true;
    Loading& loading = *m_loading;
    const bool shown = loading.covered++ >= COVERED_FRAMES;
    if (!shown || !loading.load->ready()) return false;
    ctx.work.run(m_lane);
    return loading.load->built();
}

std::optional<FrameJob::Piece> SceneChange::nextStep() {
    if (m_loading->load->built()) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t SceneChange::buildStep(uint64_t) {
    m_loading->load->step();
    return 1;
}

SceneChange::NextLoad SceneChange::nextLoad(FrameContext& ctx) {
    Request request = std::exchange(m_request, Request{});

    // Whatever a behavior asks, this end follows the server.
    if (std::string word = ctx.net.consumeSceneToLoad(); !word.empty()) {
        putAside(std::move(request.opened), OpenEnd::GivenUp);
        return {std::move(word), {}, true};
    }
    if ((m_loading && m_loading->followed) || request.world != ctx.scene.epoch()) {
        putAside(std::move(request.opened), OpenEnd::GivenUp);
        return {};
    }
    NextLoad next{std::move(request.path), std::move(request.opened)};
    if (!next.path.empty() || !request.restart) return next;

    if (m_restartHandler && m_gamesWorld != ctx.scene.epoch()) m_restartHandler();
    else if (!m_loadedScene.empty())                           next.path = m_loadedScene;
    else LOG_ERROR("A restart was asked for, but no scene has been loaded");
    if (hasFailed(next.path, request.world)) next.path.clear();
    return next;
}

void SceneChange::startLoad(FrameContext& ctx, NextLoad next) {
    const bool inFlight = m_loading && m_loading->path == next.path;
    if (m_loading && m_loading->opened && (next.opened || !inFlight)) {
        std::exchange(m_loading->opened, {})(ctx, OpenEnd::GivenUp);
    }
    if (inFlight) {
        if (next.opened) m_loading->opened = std::move(next.opened);
        m_loading->followed = m_loading->followed || next.followed;
        return;
    }
    LOG_INFO("Reading scene '%s'", next.path.c_str());
    m_loading.emplace(Loading{
        std::make_unique<SceneLoad>(next.path, ctx.resources),
        std::move(next.path),
        next.followed,
        std::move(next.opened)
    });
}

void SceneChange::advance(FrameContext& ctx) {
    using Stage = ArrivalStages::Stage;
    // Put in place within the frame that ends, so no frame of its own has run.
    const bool fresh = m_arriving.world != ctx.scene.epoch();
    if (fresh) m_arriving = Arriving::inPlace(ctx.scene.epoch());
    ArrivalStages& stages = m_arriving.stages;
    WorkTally& terrain    = m_arriving.terrain;
    terrain.setLeft(ctx.terrain ? ctx.terrain->owed : 0u);
    const uint32_t dropped = ctx.terrain ? ctx.terrain->dropped : 0u;

    const auto open = [&](Stage stage) -> uint64_t {
        switch (stage) {
            case Stage::Begun:   return ctx.clock.tick();
            case Stage::Loads:   return newestLoad(ctx.resources);
            case Stage::Terrain: return uint64_t{terrain.seen} + dropped;
            default:             return 0;
        }
    };
    const auto left = [&](Stage stage, uint64_t mark) -> uint32_t {
        switch (stage) {
            case Stage::Programs: return ctx.readiness.programs - std::min(ctx.readiness.compiled, ctx.readiness.programs);
            case Stage::Begun: {
                // Where time stands no tick comes to wait for.
                const bool stands = ctx.clock.isStopped() && !ctx.clock.isWorldWaiting();
                const bool ran    = !fresh && (stands || ctx.clock.tick() != mark);
                const bool begun  = ran && !ctx.net.awaitsSnapshot();
                return begun ? 0u : 1u + static_cast<uint32_t>(assetsLoading(ctx.resources));
            }
            case Stage::Loads:   return static_cast<uint32_t>(assetsLoading(ctx.resources, mark));
            case Stage::Terrain: return static_cast<uint32_t>(mark - std::min<uint64_t>(mark, uint64_t{terrain.done()} + dropped));
            default:             return 0;
        }
    };
    stages.advance(Stage::Programs, Stage::Uploads, open, left);

    const bool rendered = ctx.loading && ctx.uploads;
    if (!rendered && stages.stage() >= Stage::Uploads) stages.finish();

    // Development builds catch a stage that owes while nothing under way can pay it, which would hold the screen for ever.
    if constexpr (Log::ASSERTS) {
        const bool rests = (!ctx.uploads || ctx.readiness.rests) && ctx.work.rests() && assetsLoading(ctx.resources) == 0
            && (!ctx.terrain || ctx.terrain->working == 0) && !ctx.net.awaitsSnapshot();
        const bool stands = ctx.clock.isStopped() && !ctx.clock.isWorldWaiting();
        VKM_ASSERT(
            !stages.miscounted(rests, ctx.clock.tick(), stands),
            "stage '%s' of a world's arrival owes %u, and nothing under way can pay it",
            ArrivalStages::nameOf(stages.stage()),
            stages.left()
        );
    }
}

void SceneChange::publish() {
    const ArrivalStages& stages = m_arriving.stages;
    Arrival& arrival = m_arriving.arrival;
    if (stages.isOver()) {
        arrival = {};
        return;
    }
    const auto at = static_cast<size_t>(stages.stage());
    const Arrival::Stage step = STEPS[at];
    WorkTally& count = m_arriving.count;
    WorkTally& part  = m_arriving.part;
    if (arrival.stage != step)                       count = {};
    if (std::exchange(m_arriving.counted, at) != at) part  = {};
    count.setLeft(stages.left());
    part.setLeft(stages.left());
    arrival.stage = step;
    arrival.done  = count.done();
    arrival.total = count.seen;
    // The share of the open stage; where more of it is found, what was passed stands.
    const float share = part.seen > 0 ? static_cast<float>(part.done()) / static_cast<float>(part.seen) : 0.0f;
    m_arriving.passed = std::max(m_arriving.passed, static_cast<float>(at) + share);
    const auto [first, last] = std::equal_range(std::begin(STEPS), std::end(STEPS), step);
    arrival.progress = m_arriving.passed / static_cast<float>(std::size(STEPS));
    arrival.share    = (m_arriving.passed - static_cast<float>(first - std::begin(STEPS))) / static_cast<float>(last - first);
}

bool SceneChange::finish(FrameContext& ctx) {
    // Known before anything of the world that stands ends.
    const bool built = m_loading->load->build();
    if (built) {
        ctx.events.emit(WorldEnding{});
        m_loading->load->finish(ctx.scene, m_retained);
    }
    const Loading loading = *std::exchange(m_loading, std::nullopt);
    const SceneLoad& load = *loading.load;
    if (!built) {
        // A host's open and the server's word are read whatever failed before.
        const bool games = !loading.followed && !loading.opened;
        LOG_ERROR(
            "Requested scene '%s' failed to load; staying in the current one%s",
            load.path().c_str(),
            games ? ". This world's game cannot load it again" : ""
        );
        if (games)            noteFailed(load.path(), ctx.scene.epoch());
        if (loading.followed) ctx.net.worldFailed();
        if (loading.opened)   loading.opened(ctx, OpenEnd::Failed);
        return false;
    }
    // What the hooks that ended the old world asked goes with it.
    requestFrom(ctx.scene.epoch());
    m_arriving       = Arriving::inPlace(ctx.scene.epoch());
    m_arriving.scene = loading.path;
    LOG_INFO("Loaded scene '%s' on request", loading.path.c_str());
    m_loadedScene = loading.path;
    m_gamesWorld  = loading.opened ? 0 : ctx.scene.epoch();

    // Named as the project names it, however it was asked for.
    ctx.net.setWorld(load.fingerprint(), ctx.scene, Roots::toProjectRelative(load.path()));

    if (loading.opened) loading.opened(ctx, OpenEnd::Came);
    return true;
}

} // namespace Vkm::Engine
