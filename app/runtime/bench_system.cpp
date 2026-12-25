#define VKM_LOG_CATEGORY "BENCH"

#include "runtime/bench_system.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/window/window.h"

#include "build_stamp.h"
#include "core/clock.h"
#include "core/frame/bench_events.h"
#include "core/frame/frame_times.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "core/player_settings.h"
#include "base/event/event_bus.h"
#include "base/math/rotation.h"
#include "base/profiler.h"
#include "runtime/frame_stats.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/json/json_vec.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "resource/resource_manager.h"
#include "system/render/render_backend.h"
#include "core/frame/arrival/scene_change.h"

namespace Vkm::App {

namespace {

using Json = nlohmann::json;

bool readVec3(const Json& view, const char* key, glm::vec3& out) {
    const auto found = view.find(key);
    if (found == view.end() || found->size() != 3) return false;
    out = Engine::jsonToVec<3>(*found);
    return true;
}

float toFps(float ms) { return ms > 0.0f ? 1000.0f / ms : 0.0f; }

// The place is in world space, but the camera may have a parent.
void standAt(Engine::Scene& scene, Engine::EntityId eye, const BenchKey& place) {
    Engine::Transform* camera = scene.tryGet<Engine::Transform>(eye);
    if (!camera) return;
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Engine::Math::toYawPitch(place.lookAt - place.position, yaw, pitch);
    Engine::Transform world;
    world.position = place.position;
    world.rotation = Engine::Math::fromYawPitch(yaw, pitch);

    const Engine::Hierarchy* node = scene.tryGet<Engine::Hierarchy>(eye);
    const glm::mat4 parent = node && scene.isAlive(node->parent())
        ? Engine::HierarchyOperations::computeWorldMatrix(scene, node->parent())
        : glm::mat4(1.0f);
    const Engine::Transform local = Engine::Transform::fromModelMatrix(
        glm::inverse(parent) * Engine::Transform::computeModelMatrix(world)
    );
    camera->position = local.position;
    camera->rotation = local.rotation;
}

std::optional<BenchKey> placeOf(const BenchView& view, float seconds) {
    if (view.path.empty()) {
        if (!view.position) return std::nullopt;
        return BenchKey{*view.position, view.lookAt};
    }
    const float keys  = static_cast<float>(view.path.size());
    const float along = std::fmod(seconds / view.lapSeconds, 1.0f) * keys;
    const size_t at = static_cast<size_t>(along) % view.path.size();
    const BenchKey& from = view.path[at];
    const BenchKey& to   = view.path[(at + 1) % view.path.size()];
    const float t = along - std::floor(along);
    return BenchKey{glm::mix(from.position, to.position, t), glm::mix(from.lookAt, to.lookAt, t)};
}

std::optional<BenchTier> readTier(const std::filesystem::path& file, const Json& row) {
    BenchTier         tier;
    const std::string name = row.value("tier", "");
    const char* named = name.c_str();
    if (!Engine::Reflect::enumFromNameChecked(name, tier.preset)) {
        LOG_ERROR("%s: '%s' is not a quality tier", file.string().c_str(), named);
        return std::nullopt;
    }
    tier.averageMs = Engine::numberAt(row, "averageMs", 0.0f);
    tier.low1Ms    = Engine::numberAt(row, "low1Ms", 0.0f);
    // With a budget of 0 the tier could only fail.
    if (tier.averageMs <= 0.0f || tier.low1Ms <= 0.0f) {
        LOG_ERROR("%s: tier '%s' needs an averageMs and a low1Ms over 0", file.string().c_str(), named);
        return std::nullopt;
    }
    return tier;
}

std::optional<BenchView> readView(const std::filesystem::path& file, const Json& row) {
    BenchView view;
    view.name  = row.value("name", "");
    view.scene = row.value("scene", "");
    const char* named = view.name.c_str();
    glm::vec3 position{0.0f};
    if (readVec3(row, "position", position)) {
        view.position = position;
        if (!readVec3(row, "lookAt", view.lookAt)) {
            LOG_ERROR("%s: view '%s' has a position and nothing to look at", file.string().c_str(), named);
            return std::nullopt;
        }
    }
    if (const auto sun = row.find("sunElevation"); sun != row.end()) {
        view.sunElevation = Engine::jsonToNumber<float>(*sun);
    }
    for (const Json& key : row.value("path", Json::array())) {
        BenchKey place;
        if (!readVec3(key, "position", place.position) || !readVec3(key, "lookAt", place.lookAt)) {
            LOG_ERROR("%s: a key of view '%s' lacks a position or a lookAt", file.string().c_str(), named);
            return std::nullopt;
        }
        view.path.push_back(place);
    }
    view.lapSeconds = Engine::numberAt(row, "lapSeconds", 0.0f);
    if (!view.path.empty() && view.lapSeconds <= 0.0f) {
        LOG_ERROR("%s: view '%s' has a path and no lapSeconds", file.string().c_str(), named);
        return std::nullopt;
    }
    return view;
}

// A later report never has fewer jobs.
void addWorst(std::vector<Engine::FrameWork::Report>& most, const std::vector<Engine::FrameWork::Report>& frame) {
    most.resize(frame.size());
    for (size_t i = 0; i < frame.size(); ++i) {
        most[i].name             = frame[i].name;
        most[i].worst.cpu        = std::max(most[i].worst.cpu, frame[i].worst.cpu);
        most[i].worst.gpuCharged = std::max(most[i].worst.gpuCharged, frame[i].worst.gpuCharged);
        most[i].worst.units      = std::max(most[i].worst.units, frame[i].worst.units);
        most[i].gpuTimed         = std::max(most[i].gpuTimed, frame[i].gpuTimed);
    }
}

// So that a report from another machine says what it measured.
Json buildKind() {
#if defined(VKM_SHIPPING)
    constexpr bool shipping = true;
#else
    constexpr bool shipping = false;
#endif
    return {
        {"engine", VKM_ENGINE_VERSION},
        {"commit", APP_COMMIT_HASH},
        {"shipping", shipping},
        {"profiler", VKM_PROFILER != 0},
        {"asserts", Log::ASSERTS},
    };
}

float averageOf(const std::vector<float>& ms) {
    if (ms.empty()) return 0.0f;
    double sum = 0.0;
    for (const float frame : ms) sum += frame;
    return static_cast<float>(sum / static_cast<double>(ms.size()));
}

Json workSpent(const std::vector<Engine::FrameWork::Report>& work) {
    Json jobs = Json::array();
    for (const Engine::FrameWork::Report& job : work) {
        if (job.worst.units == 0) continue;
        const double cpuMs     = job.worst.cpu * 1000.0;
        const double gpuMs     = job.gpuTimed * 1000.0;
        const double chargedMs = job.worst.gpuCharged * 1000.0;
        LOG_INFO(
            "       %-32s worst %6.2f ms CPU  %6.2f ms GPU  most %8llu units  estimated %6.2f ms GPU",
            job.name,
            cpuMs,
            gpuMs,
            static_cast<unsigned long long>(job.worst.units),
            chargedMs
        );
        jobs.push_back({
            {"job", job.name},
            {"worstCpuMs", cpuMs},
            {"worstGpuMs", gpuMs},
            {"mostUnits", job.worst.units},
            {"estimatedGpuMs", chargedMs},
        });
    }
    return jobs;
}

} // namespace

void closeMenus(Engine::Scene& scene) {
    scene.forEach<Engine::UICanvas>([&scene](Engine::EntityId entity, const Engine::UICanvas& canvas) {
        if (canvas.pausesGame) Engine::setHidden(scene, entity, true);
    });
}

std::optional<BenchPlan> loadBenchPlan(const std::filesystem::path& file) {
    Json doc;
    if (!Engine::readJsonFile(file, doc, "Bench plan")) return std::nullopt;
    if (!doc.is_object()) {
        LOG_ERROR("%s is not a bench plan: it holds no object", file.string().c_str());
        return std::nullopt;
    }

    BenchPlan plan;
    plan.warmupSeconds = Engine::numberAt(doc, "warmupSeconds", plan.warmupSeconds);
    plan.seconds       = Engine::numberAt(doc, "seconds", plan.seconds);
    // Beside the plan, because the runtime may be a packaged game in another folder.
    plan.resultsDir = file.parent_path() / Engine::Roots::Folder::logs / "bench";

    for (const Json& row : doc.value("tiers", Json::array())) {
        std::optional<BenchTier> tier = readTier(file, row);
        if (!tier) return std::nullopt;
        plan.tiers.push_back(*tier);
    }
    for (const Json& row : doc.value("views", Json::array())) {
        std::optional<BenchView> view = readView(file, row);
        if (!view) return std::nullopt;
        plan.views.push_back(std::move(*view));
    }

    if (plan.tiers.empty() || plan.views.empty()) {
        LOG_ERROR("%s names no tiers or no views", file.string().c_str());
        return std::nullopt;
    }
    return plan;
}

BenchSystem::BenchSystem(BenchPlan plan, Now now)
    : m_plan(std::move(plan))
    , m_now(now)
{}

BenchSystem::~BenchSystem() = default;

void BenchSystem::startView(Engine::FrameContext& ctx) {
    const BenchView& view = m_plan.views[m_view];
    // Set before the open, so that the world is made for this tier only.
    ctx.player.setQuality(m_plan.tiers[m_tier].preset);
    const std::string& scene    = view.scene.empty() ? ctx.project.entryScene : view.scene;
    const std::string& standing = m_scene ? *m_scene : ctx.project.entryScene;
    if (scene == standing && ctx.scene.epoch() == m_world) {
        beginRun(ctx);
        return;
    }
    m_phase = Phase::Arriving;
    m_scene = scene;
    m_world = 0;
    openScene(ctx);
}

void BenchSystem::openScene(Engine::FrameContext& ctx) {
    using End = Engine::SceneChange::OpenEnd;
    const auto opened = [this](Engine::FrameContext& at, End end) {
        if (end == End::Came) {
            m_world = at.scene.epoch();
        } else if (end == End::Failed) {
            LOG_ERROR(
                "The bench could not time view '%s': its scene '%s' did not load",
                m_plan.views[m_view].name.c_str(),
                m_scene->c_str()
            );
            m_passed = false;
            finish(at);
        }
    };
    ctx.sceneChange.open(*m_scene, ctx.scene.epoch(), opened);
}

bool BenchSystem::isViewWorld(const Engine::Scene& world) const {
    if (!m_scene) return true;
    const bool came = m_world != 0;
    return came && (m_plan.views[m_view].scene.empty() || world.epoch() == m_world);
}

void BenchSystem::readWorld(Engine::FrameContext& ctx) {
    m_world      = ctx.scene.epoch();
    m_sceneSun   = ctx.scene.environment().sky.sunElevation;
    m_gameCamera = ctx.camera.of(ctx.scene);
    if (const Engine::Transform* pose = ctx.scene.tryGet<Engine::Transform>(m_gameCamera)) m_gamePose = *pose;
    std::error_code ec;
    std::filesystem::create_directories(m_plan.resultsDir, ec);
    // A frame that the display holds back says nothing about its own cost.
    if (ctx.window) ctx.window->setVSync(false);
    startView(ctx);
}

void BenchSystem::beginRun(Engine::FrameContext& ctx) {
    const BenchView& view = m_plan.views[m_view];
    ctx.scene.environment().sky.sunElevation = view.sunElevation.value_or(m_sceneSun);
    // An earlier view may have moved the game's camera.
    Engine::Transform* camera = ctx.scene.tryGet<Engine::Transform>(m_gameCamera);
    if (camera && !view.position && view.path.empty()) *camera = m_gamePose;
    m_phase = Phase::Settling;
    // The loading screen stays until the world is ready for the run's tier and sun.
    ctx.sceneChange.coverUntilReady();
    ctx.events.enqueue(Engine::BenchViewEvent{view.name});
    showView(ctx);
}

void BenchSystem::showView(Engine::FrameContext& ctx) {
    const std::optional<BenchKey> place = placeOf(m_plan.views[m_view], m_run.seconds);
    if (place) standAt(ctx.scene, ctx.camera.of(ctx.scene), *place);
    // An open menu would pause the world.
    closeMenus(ctx.scene);
}

void BenchSystem::waitOn(const Engine::FrameContext& ctx, float frameMs) {
    const float run    = m_plan.warmupSeconds + m_plan.seconds;
    const bool  longer = m_waited > run;
    m_waited += frameMs / 1000.0f;
    if (longer || m_waited <= run) return;

    char status[96];
    Engine::statusLine(ctx.sceneChange.arrival(), status, sizeof(status));
    LOG_WARNING(
        "The bench has waited %.0f s for the world of view '%s', longer than a run takes: %s",
        m_waited,
        m_plan.views[m_view].name.c_str(),
        status
    );
}

void BenchSystem::addFrame(const Engine::FrameContext& ctx, float frameMs) {
    m_run.frames.push_back(frameMs);
    m_run.busy.push_back(static_cast<float>(ctx.times.worked * 1000.0));
    if (ctx.times.gpu) m_run.gpu.push_back(static_cast<float>(*ctx.times.gpu * 1000.0));
    if (ctx.times.latency) m_run.latency.push_back(static_cast<float>(*ctx.times.latency * 1000.0));
    addWorst(m_run.work, ctx.work.report());
}

void BenchSystem::endRun(Engine::FrameContext& ctx) {
    const BenchTier& tier = m_plan.tiers[m_tier];
    const BenchView& view = m_plan.views[m_view];
    const char* name = Engine::Reflect::enumName(tier.preset);
    const FrameStats stats = summarizeFrames(m_run.frames);

    const bool fits   = stats.averageMs <= tier.averageMs && stats.low1Ms <= tier.low1Ms;
    const bool steady = isSteady(stats);
    m_passed = m_passed && fits && steady;
    const float busyMs = averageOf(m_run.busy);
    const float gpuMs  = averageOf(m_run.gpu);

    // A run without a window, as in the tests, has the size 0.
    const Platform::Window* window = ctx.window.get();

    LOG_INFO(
        "%-6s %-10s %6.1f fps  %6.2f ms  1%% low %6.1f  0.1%% low %6.1f  worst %6.2f ms  spikes %4zu  %s",
        name,
        view.name.c_str(),
        toFps(stats.averageMs),
        stats.averageMs,
        toFps(stats.low1Ms),
        toFps(stats.low01Ms),
        stats.worstMs,
        stats.spikes,
        !fits ? "OVER BUDGET" : !steady ? "UNSTEADY" : "fits"
    );
    if (m_run.gpu.empty()) LOG_INFO("       frame thread %6.2f ms  GPU untimed", busyMs);
    else               LOG_INFO("       frame thread %6.2f ms  GPU %6.2f ms", busyMs, gpuMs);

    m_results.push_back({
        {"tier", name},
        {"view", view.name},
        {"width", window ? window->width() : 0},
        {"height", window ? window->height() : 0},
        {"frames", stats.frames},
        {"averageMs", stats.averageMs},
        {"medianMs", stats.medianMs},
        {"low1Ms", stats.low1Ms},
        {"low01Ms", stats.low01Ms},
        {"worstMs", stats.worstMs},
        {"spikes", stats.spikes},
        {"fits", fits},
        {"steady", steady},
        {"workMs", busyMs},
        // Null where the backend times nothing, so that no reader takes a zero for a GPU that did nothing.
        {"gpuMs", m_run.gpu.empty() ? Json(nullptr) : Json(gpuMs)},
        {"latencyMs", m_run.latency.empty() ? Json(nullptr) : Json(averageOf(m_run.latency))},
        {"build", buildKind()},
        {"work", workSpent(m_run.work)},
        // As the run ended. A missing asset stays counted until it loads, so the row where the count grows names its view.
        {"missingAssets", ctx.resources.missingAssets()},
    });

    // After the last frame that counts, so that writing it costs none of them.
    ctx.graphics.saveScreenshot(
        (m_plan.resultsDir / (std::string(name) + "_" + Engine::Roots::fileNameOf(view.name) + ".png")).string()
    );

    m_run = {};
}

void BenchSystem::update(Engine::FrameContext& ctx) {
    if (m_phase == Phase::Finished) return;

    // The last frame ends here, and its length, its work and whether the world was covered are all read here.
    const std::chrono::steady_clock::time_point now = m_now();
    const float frameMs = m_last ? std::chrono::duration<float, std::milli>(now - *m_last).count() : 0.0f;
    m_last = now;
    const bool hidden = std::exchange(m_covered, ctx.sceneChange.covered());

    if (m_phase != Phase::Timing || hidden) waitOn(ctx, frameMs);
    else m_waited = 0.0f;

    if (m_phase == Phase::Arriving) {
        // Asked in every frame, because the game may ask for another scene too, and the last one to ask wins.
        if (!isViewWorld(ctx.scene)) openScene(ctx);
        // While the splash or the loading screen hides the world, its sun and camera may still change.
        else if (!m_covered) readWorld(ctx);
        return;
    }

    // The next run begins one frame after the last one ended, so that the screenshot still shows the last run's sun and tier.
    if (m_phase == Phase::Between) {
        if (++m_view == m_plan.views.size()) {
            m_view = 0;
            ++m_tier;
        }
        if (m_tier == m_plan.tiers.size()) {
            finish(ctx);
            return;
        }
        startView(ctx);
        return;
    }

    // The run goes on. If it began again, it would never end in a game that restarts often.
    if (ctx.scene.epoch() != m_world) {
        LOG_INFO(
            "The game replaced the world of view '%s': its scene is opened again, and its run goes on",
            m_plan.views[m_view].name.c_str()
        );
        startView(ctx);
        return;
    }

    showView(ctx);
    bool timed = false;
    if (m_phase == Phase::Settling) {
        if (!m_covered) m_phase = Phase::Timing;
    } else if (!hidden) {
        m_run.seconds += frameMs / 1000.0f;
        timed = m_run.seconds >= m_plan.warmupSeconds;
    }
    if (timed) addFrame(ctx, frameMs);
    ctx.work.forgetWorst();
    if (!timed || m_run.seconds < m_plan.warmupSeconds + m_plan.seconds) return;

    endRun(ctx);
    m_phase = Phase::Between;
}

void BenchSystem::shutdown(Engine::FrameContext&) {
    if (m_phase == Phase::Finished) return;
    LOG_ERROR("The bench was closed before its last view: it wrote no report, and it fails");
}

void BenchSystem::finish(Engine::FrameContext& ctx) {
    m_phase = Phase::Finished;
    // A world drawn without its assets is not the world the budget is for.
    if (const size_t missing = ctx.resources.missingAssets(); missing > 0) {
        LOG_ERROR("The bench fails: %zu asset(s) did not load, as the log says above", missing);
        m_passed = false;
    }
    const std::filesystem::path report = m_plan.resultsDir / "report.json";
    Json results = std::move(m_results);
    // Without a report there is nothing to compare, so the bench fails.
    m_passed = Engine::writeJsonFile(report, results, "Bench report") && m_passed;
    LOG_INFO("Bench %s: %s", m_passed ? "passed" : "FAILED", report.string().c_str());
    ctx.ending = true;
}

} // namespace Vkm::App
