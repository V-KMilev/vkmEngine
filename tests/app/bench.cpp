// The bench of `vkm_runtime --bench`, run in this process without a display.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"

#include "base/event/event_bus.h"
#include "base/profiler.h"
#include "base/reflect/enum_names.h"
#include "core/clock.h"
#include "core/frame/bench_events.h"
#include "core/frame/frame_times.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "core/member_job.h"
#include "core/player_settings.h"
#include "core/system.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/ui_build.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "host.h"
#include "io/project/project.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "runtime/bench_system.h"
#include "runtime/frame_stats.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::App::BenchPlan;
using Vkm::App::BenchSystem;
using Vkm::App::isSteady;
using Vkm::App::summarizeFrames;

namespace {

constexpr int FRAMES = 1000;  // The most frames a bench runs here.

// The bench looks once a frame.
std::chrono::steady_clock::time_point evenFrames() {
    static std::chrono::steady_clock::time_point s_now{std::chrono::hours(1)};
    return s_now += std::chrono::milliseconds(10);
}

std::chrono::steady_clock::time_point hitchingFrames() {
    static int s_looks = 0;
    static std::chrono::steady_clock::time_point s_now;
    return s_now += std::chrono::milliseconds(++s_looks % 10 == 0 ? 30 : 10);
}

// Set g_looks to 0 to start over.
constexpr int SLOW_LOOKS = 30;
int g_looks = 0;
std::chrono::steady_clock::time_point slowStart() {
    static std::chrono::steady_clock::time_point s_now;
    return s_now += std::chrono::milliseconds(++g_looks <= SLOW_LOOKS ? 30 : 10);
}

float g_pacedMs = 0.0f;  ///< Set by Paced each frame.
std::chrono::steady_clock::time_point pacedFrames() {
    static std::chrono::steady_clock::time_point s_now;
    return s_now += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float, std::milli>(g_pacedMs));
}

BenchPlan planOf(const std::filesystem::path& root, float seconds, float budgetMs = 100.0f) {
    const std::filesystem::path file = root / "bench.json";
    const std::string budget = std::to_string(budgetMs);
    writeText(
        file,
        R"({ "warmupSeconds": 0, "seconds": )" + std::to_string(seconds)
            + R"(, "tiers": [{ "tier": "Low", "averageMs": )" + budget + R"(, "low1Ms": )" + budget + R"( }],)"
            + R"( "views": [{ "name": "spawn" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(file);
    REQUIRE(plan);
    return std::move(*plan);
}

bool benchPasses(BenchPlan plan, int frames, BenchSystem::Now now = &evenFrames) {
    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(plan),
        now
    );
    game.run(frames);
    return bench.passed();
}

constexpr float FIRST_SUN  = -10.0f;
constexpr float SECOND_SUN = 30.0f;

void playTwoScenes(Game& game, const std::filesystem::path& root, const std::string& plan) {
    const std::filesystem::path scenes = root / Roots::Folder::scenes;
    Scene first;
    first.environment().sky.sunElevation = FIRST_SUN;
    Scene second;
    second.environment().sky.sunElevation = SECOND_SUN;
    REQUIRE(SceneSerializer::save(first, ResourceManager{}, (scenes / "first.json").string()));
    REQUIRE(SceneSerializer::save(second, ResourceManager{}, (scenes / "second.json").string()));
    writeText(root / Project::FILE, R"({"name": "Benched", "entryScene": "scenes/first.json"})");
    writeText(root / "bench.json", plan);

    const std::optional<Project> project = loadProject(root);
    REQUIRE(project);
    game.engine().open(*project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine()));
}

std::filesystem::path reportOf(const std::filesystem::path& root) {
    return root / Roots::Folder::logs / "bench" / "report.json";
}

nlohmann::json rowsOf(const std::filesystem::path& root) {
    nlohmann::json rows;
    REQUIRE(readJsonFile(reportOf(root), rows, "Bench report"));
    return rows;
}

EntityId addTarget(Scene& scene) {
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    return id;
}

EntityId addFollower(Scene& scene, EntityId target) {
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, Camera{});
    FollowCamera follow;
    follow.target = target;
    scene.add(id, follow);
    return id;
}

nlohmann::json onlyRow(const std::filesystem::path& root) {
    const nlohmann::json rows = rowsOf(root);
    REQUIRE(rows.size() == 1u);
    return rows[0];
}

uint64_t mostPaced(const nlohmann::json& row) {
    for (const nlohmann::json& job : row["work"]) {
        if (job["job"] == "Bench/Paced") return job["mostUnits"].get<uint64_t>();
    }
    return 0;
}

// A run that read its times and its work off different frames would report two different numbers.
class Paced final : public System {
    public:
        using Pace = std::function<uint64_t(const FrameContext&)>;

        explicit Paced(Pace pace) : m_pace(std::move(pace)) { m_lane.add(m_job, 0, "Bench/Paced"); }
        ~Paced() override = default;

        Paced(const Paced& other) = delete;
        Paced& operator=(const Paced& other) = delete;

        Paced(Paced && other) = delete;
        Paced& operator=(Paced && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            m_owed    = m_pace(ctx);
            g_pacedMs = static_cast<float>(m_owed);
            ctx.work.run(m_lane);
        }

    private:
        std::optional<FrameJob::Piece> next() {
            if (m_owed == 0) return std::nullopt;
            return FrameJob::Piece{0, m_owed, false};
        }

        uint64_t run(uint64_t) { return std::exchange(m_owed, 0); }

    private:
        Pace             m_pace;
        uint64_t         m_owed = 0;  ///< Units still to run in this frame.
        MemberJob<Paced> m_job{*this, &Paced::next, &Paced::run};
        FrameLane        m_lane;
};

// Stands in for Engine::present and the backend, which leave a run without a window at no wait and no GPU time.
class Times final : public System {
    public:
        explicit Times(FrameTimes times) : m_times(times) {}
        ~Times() override = default;

        Times(const Times& other) = delete;
        Times& operator=(const Times& other) = delete;

        Times(Times && other) = delete;
        Times& operator=(Times && other) = delete;

    public:
        void update(FrameContext& ctx) override { ctx.times = m_times; }

    private:
        FrameTimes m_times;
};

class Owing final : public System {
    public:
        Owing() = default;
        ~Owing() override = default;

        Owing(const Owing& other) = delete;
        Owing& operator=(const Owing& other) = delete;

        Owing(Owing && other) = delete;
        Owing& operator=(Owing && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ctx.readiness.programs = 1;
            ctx.readiness.compiled = ++m_frame < SLOW_LOOKS ? 0 : 1;
            ctx.readiness.uploads  = 1;
        }

    private:
        int m_frame = 0;
};

class Readying final : public System {
    public:
        explicit Readying(int frames) : m_frames(frames) {}
        ~Readying() override = default;

        Readying(const Readying& other) = delete;
        Readying& operator=(const Readying& other) = delete;

        Readying(Readying && other) = delete;
        Readying& operator=(Readying && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            if (const std::optional<GraphicsPreset> tier = ctx.graphics.quality(ctx.player.settings().graphics); tier != m_tier) {
                m_tier      = tier;
                m_compiling = 0;
            }
            ctx.readiness.programs = 1;
            ctx.readiness.compiled = m_compiling < m_frames ? 0 : 1;
            m_compiling += m_compiling < m_frames ? 1 : 0;
        }

    private:
        int                           m_frames;
        int                           m_compiling = 0;  ///< Frames that it has compiled in so far, in this tier.
        std::optional<GraphicsPreset> m_tier;
};

class Pictures final : public System {
    public:
        Pictures() = default;
        ~Pictures() override = default;

        Pictures(const Pictures& other) = delete;
        Pictures& operator=(const Pictures& other) = delete;

        Pictures(Pictures && other) = delete;
        Pictures& operator=(Pictures && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            const std::filesystem::path asked = ctx.graphics.consumeScreenshotRequest();
            if (asked.empty()) return;
            const std::optional<GraphicsPreset> tier = ctx.graphics.quality(ctx.player.settings().graphics);
            m_taken.emplace_back(asked.stem().string(), tier ? Reflect::enumName(*tier) : "none");
        }

        const std::vector<std::pair<std::string, std::string>>& taken() const { return m_taken; }

    private:
        std::vector<std::pair<std::string, std::string>> m_taken;
};

// Add it before the bench, as the behaviors are.
class Passer final : public System {
    public:
        enum class Asks { Never, Once, InEveryFrame };

        explicit Passer(Asks asks) : m_asks(asks) {}
        ~Passer() override = default;

        Passer(const Passer& other) = delete;
        Passer& operator=(const Passer& other) = delete;

        Passer(Passer && other) = delete;
        Passer& operator=(Passer && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            const uint64_t world = ctx.scene.epoch();
            const bool     first = ctx.scene.environment().sky.sunElevation == FIRST_SUN;
            if (std::exchange(m_world, world) != world) {
                m_came = ctx.clock.tick();
                m_seconds += first ? 0 : 1;
            }
            shown += first || ctx.sceneChange.covered() ? 0 : 1;
            const uint64_t age = ctx.clock.tick() - m_came;
            const uint64_t due = first ? FIRST_TICKS : m_seconds == 1 ? UNSHOWN_TICKS : SECOND_TICKS;
            if (m_seconds == 0 || age < due || (age > due && m_asks != Asks::InEveryFrame)) return;
            if (first && m_asks == Asks::Never) return;
            ctx.sceneChange.load("scenes/first.json", world);
            passed += first ? 1 : 0;
        }

    public:
        int passed = 0;  ///< Frames in which it asked from a world of the first scene.
        int shown  = 0;  ///< Frames in which a world of the second scene showed.

    private:
        static constexpr uint64_t FIRST_TICKS   = 2;   ///< The bench's open is still covered then.
        static constexpr uint64_t UNSHOWN_TICKS = 0;   ///< In the first frame, which is covered.
        static constexpr uint64_t SECOND_TICKS  = 30;  ///< In the middle of a run, which has 50.

    private:
        Asks     m_asks;
        int      m_seconds = 0;  ///< Worlds of the second scene so far. It asks for nothing before the first of them.
        uint64_t m_world   = 0;
        uint64_t m_came    = 0;
};

} // namespace

TEST("a run is steady while its slowest 1% average under 1.5 times its average and no frame takes twice its median, each held to no less than a display's frame") {
    const std::vector<float> even(1000, 4.0f);
    CHECK(isSteady(summarizeFrames(even)));

    // More than twice the median.
    std::vector<float> spiked = even;
    spiked[500] = 8.5f;
    CHECK(!isSteady(summarizeFrames(spiked)));

    // None is a spike, but the slowest 1% average too far from the whole.
    std::vector<float> slowTail = even;
    for (size_t i = 0; i < 10; ++i) slowTail[i] = 7.9f;
    CHECK(summarizeFrames(slowTail).spikes == 0u);
    CHECK(!isSteady(summarizeFrames(slowTail)));

    // Frames shorter than one of the display's are no hitch, even at three times the rest.
    std::vector<float> fast(1000, 1.0f);
    for (size_t i = 0; i < 10; ++i) fast[i] = 3.0f;
    fast[500] = 6.0f;
    CHECK(summarizeFrames(fast).spikes == 0u);
    CHECK(isSteady(summarizeFrames(fast)));

    fast[600] = 9.0f;
    CHECK(summarizeFrames(fast).spikes == 1u);
    CHECK(!isSteady(summarizeFrames(fast)));
}

TEST("a run's lows are the averages of its slowest 1% and its slowest 0.1% of frames") {
    std::vector<float> frames(2000, 4.0f);
    frames[3] = 30.0f;
    frames[4] = 10.0f;
    for (size_t i = 10; i < 28; ++i) frames[i] = 5.0f;
    const auto stats = summarizeFrames(frames);
    CHECK_NEAR(stats.low1Ms, (30.0f + 10.0f + 18 * 5.0f) / 20.0f, 1e-5f);
    CHECK_NEAR(stats.low01Ms, (30.0f + 10.0f) / 2.0f, 1e-5f);
    CHECK_NEAR(stats.worstMs, 30.0f, 1e-5f);
}

TEST("a bench closed before its last view fails, and says it wrote no report") {
    const std::filesystem::path root = openProject("bench");

    CHECK(!benchPasses(planOf(root, 600.0f), 3));
    CHECK(countInLog("The bench was closed before its last view: it wrote no report, and it fails") == 1);
    CHECK(!std::filesystem::exists(reportOf(root)));
}

TEST("a finished bench passes with its report written, and fails when the report cannot be") {
    const std::filesystem::path written = openProject("written");
    CHECK(benchPasses(planOf(written, 0.0f), FRAMES));
    CHECK(std::filesystem::exists(reportOf(written)));

    // A file stands where the report's folder would go.
    const std::filesystem::path refused = openProject("refused");
    writeText(refused / Roots::Folder::logs / "bench", "not a folder");
    CHECK(!benchPasses(planOf(refused, 0.0f), FRAMES));
    CHECK(countInLog("Bench report '") == 1);
    CHECK(countInLog("closed before its last view") == 0);
}

TEST("a finished bench fails on a view over its budget, and on one whose frames were not steady") {
    const std::filesystem::path root = openProject("verdict");
    CHECK(benchPasses(planOf(root, 0.2f, 20.0f), FRAMES));

    CHECK(!benchPasses(planOf(root, 0.2f, 5.0f), FRAMES));
    const nlohmann::json over = onlyRow(root);
    CHECK(over["fits"] == false);
    CHECK(over["steady"] == true);

    CHECK(!benchPasses(planOf(root, 0.2f, 100.0f), FRAMES, &hitchingFrames));
    const nlohmann::json hitching = onlyRow(root);
    CHECK(hitching["fits"] == true);
    CHECK(hitching["steady"] == false);

    // The average is within the budget, but the slowest 1% is not.
    CHECK(!benchPasses(planOf(root, 0.2f, 20.0f), FRAMES, &hitchingFrames));
    CHECK(onlyRow(root)["fits"] == false);
}

TEST("a bench fails when an asset did not load, says how many, and each run's row counts them as it ended") {
    const std::filesystem::path root = openProject("unloaded");
    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        planOf(root, 0.0f),
        &evenFrames
    );
    // Asked for twice, as by two entities of a world.
    const Loader loader(game.engine().resources());
    for (int ask = 0; ask < 2; ++ask) CHECK(!loadAsset<MaterialAsset>("assets/gone.material", loader));
    game.run(FRAMES);
    CHECK(!bench.passed());
    CHECK(onlyRow(root)["missingAssets"] == 1);
    CHECK(countInLog("The bench fails: 1 asset(s) did not load") == 1);
}

TEST("a run's report gives the most each job of the frame's work spent in one of the frames it timed, from the first of them") {
    const std::filesystem::path root = openProject("work");

    // Each frame is shorter than the one before and does less, so the most of a run is that of its first timed frame.
    constexpr uint64_t FIRST = 1000;
    uint64_t next = FIRST;
    Game game;
    game.engine().addSystem<BenchSystem>(SystemStage::Simulation, planOf(root, 5.0f, 2000.0f), &pacedFrames);
    game.engine().addSystem<Paced>(SystemStage::Transform, [&next](const FrameContext&) { return next--; });
    game.run(FRAMES / 10);

    const nlohmann::json row = onlyRow(root);
    const float worst = row["worstMs"].get<float>();
    CHECK(row["frames"].get<int>() > 1);
    CHECK(worst < static_cast<float>(FIRST));
    CHECK_NEAR(worst, static_cast<float>(mostPaced(row)), 1e-1f);
}

TEST("a run's report gives what the frame thread spent before present, what the GPU took and how long after its input a frame was shown, or null where nothing timed it") {
    const std::filesystem::path root = openProject("times");
    // Frames of 10 ms (evenFrames): 6 spent before present, 4 waited in it.
    for (const std::optional<double> gpu : {std::optional<double>(0.003), std::optional<double>()}) {
        Game game;
        const std::optional<double> latency = gpu ? std::optional<double>(0.009) : std::nullopt;
        game.engine().addSystem<Times>(SystemStage::Input, FrameTimes{0.006, 0.004, gpu, latency});
        game.engine().addSystem<BenchSystem>(SystemStage::Simulation, planOf(root, 0.5f), &evenFrames);
        game.run(FRAMES);

        const nlohmann::json row = onlyRow(root);
        CHECK_NEAR(row["workMs"].get<float>(), 6.0f, 1e-3f);
        if (gpu) {
            CHECK_NEAR(row["gpuMs"].get<float>(), 3.0f, 1e-3f);
            CHECK_NEAR(row["latencyMs"].get<float>(), 9.0f, 1e-3f);
        } else {
            CHECK(row["gpuMs"].is_null());
            CHECK(row["latencyMs"].is_null());
        }
    }
}

TEST("a run's report says what build measured it: the engine's version, whether it ships, profiles and asserts, and its commit") {
    const std::filesystem::path root = openProject("build");
    REQUIRE(benchPasses(planOf(root, 0.2f), FRAMES));

    const nlohmann::json build = onlyRow(root)["build"];
    CHECK(build["engine"] == VKM_ENGINE_VERSION);
    CHECK(build["shipping"] == false);
    CHECK(build["profiler"] == (VKM_PROFILER != 0));
    CHECK(build["asserts"] == Vkm::Log::ASSERTS);
    CHECK(!build["commit"].get<std::string>().empty());
}

TEST("each run's report is of its own frames and their work, none of the run's before it") {
    const std::filesystem::path root = openProject("runs");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0.5, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }], "views": [{ "name": "spawn" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(SystemStage::Simulation, std::move(*plan), &pacedFrames);
    const auto pace = [](const FrameContext& ctx) -> uint64_t { return ctx.graphics.quality(ctx.player.settings().graphics) == GraphicsPreset::Max ? 10 : 20; };
    game.engine().addSystem<Paced>(SystemStage::Transform, pace);
    game.run(FRAMES);

    CHECK(bench.passed());
    const nlohmann::json rows = rowsOf(root);
    REQUIRE(rows.size() == 2u);
    for (const size_t run : {size_t{0}, size_t{1}}) {
        const uint64_t paced = run == 0 ? 20 : 10;
        CHECK_NEAR(rows[run]["averageMs"].get<float>(), static_cast<float>(paced), 1e-1f);
        CHECK_NEAR(rows[run]["worstMs"].get<float>(), static_cast<float>(paced), 1e-1f);
        CHECK(mostPaced(rows[run]) == paced);
    }
}

TEST("a frame a loading screen covers in the middle of a run is not timed, nor its work counted") {
    const std::filesystem::path root = openProject("covered");

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(SystemStage::Simulation, planOf(root, 0.5f), &pacedFrames);
    game.engine().addSystem<Paced>(SystemStage::Transform, [](const FrameContext& ctx) -> uint64_t { return ctx.sceneChange.covered() ? 300 : 10; });
    // The world is covered for five frames in the middle of the run.
    int covered = 0;
    game.run(FRAMES, [&](int frame) {
        game.engine().sceneChange().setSplashShows(frame >= 20 && frame < 25);
        covered += frame >= 20 && game.engine().sceneChange().covered() ? 1 : 0;
    });

    CHECK(bench.passed());
    CHECK(covered == 5);
    const nlohmann::json row = onlyRow(root);
    CHECK_NEAR(row["worstMs"].get<float>(), 10.0f, 1e-1f);
    CHECK(mostPaced(row) == 10u);
    CHECK_NEAR(row["averageMs"].get<float>() * row["frames"].get<float>(), 500.0f, 10.0f + 1e-1f);
}

TEST("a bench whose world never comes up says once that it waits longer than a run takes, and how far the world has come") {
    const std::filesystem::path root = openProject("never");

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(SystemStage::Simulation, planOf(root, 0.2f), &evenFrames);
    game.engine().addSystem<Readying>(SystemStage::Render, FRAMES);
    // A frame takes 10 ms, and nothing may be logged in the first 150 ms.
    game.run(100, [](int frame) {
        if (frame == 15) CHECK(countInLog("The bench has waited") == 0);
    });

    CHECK(!bench.passed());
    CHECK(countInLog("The bench has waited") == 1);
    CHECK(countInLog("longer than a run takes: Compiling shaders 0 / 1") == 1);
}

TEST("a bench says nothing of waits each shorter than a run takes, however long they are together") {
    const std::filesystem::path root = openProject("waits");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0.2, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }], "views": [{ "name": "spawn" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(SystemStage::Simulation, std::move(*plan), &evenFrames);
    game.engine().addSystem<Readying>(SystemStage::Render, 15);
    // Covered by the splash from its first frame, as when a host starts.
    game.engine().sceneChange().setSplashShows(true);
    game.run(FRAMES, [&game](int) { game.engine().sceneChange().setSplashShows(false); });

    CHECK(bench.passed());
    CHECK(countInLog("The bench has waited") == 0);
}

TEST("a run's warm-up is not timed") {
    const std::filesystem::path root = openProject("warm");
    BenchPlan plan = planOf(root, 0.2f);
    // Longer than the 0.9 s of the slow frames.
    plan.warmupSeconds = 1.5f;
    g_looks            = 0;

    CHECK(benchPasses(std::move(plan), FRAMES, &slowStart));
    CHECK_NEAR(onlyRow(root)["worstMs"].get<float>(), 10.0f, 1e-3f);
}

TEST("a run waits until its world has come up, then times every frame, though the renderer owes an upload in each of them") {
    const std::filesystem::path root = openProject("owing");
    g_looks = 0;

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        planOf(root, 0.2f),
        &slowStart
    );
    game.engine().addSystem<Owing>(SystemStage::Render);
    game.run(FRAMES);

    CHECK(bench.passed());
    CHECK_NEAR(onlyRow(root)["worstMs"].get<float>(), 10.0f, 1e-3f);
}

TEST("a run's picture is drawn at its own tier, as the next run begins a frame later") {
    const std::filesystem::path root = openProject("pictures");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }], "views": [{ "name": "spawn" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    game.engine().addSystem<BenchSystem>(SystemStage::Simulation, std::move(*plan), &evenFrames);
    const Pictures& pictures = game.engine().addSystem<Pictures>(SystemStage::Transform);
    game.run(FRAMES);

    REQUIRE(pictures.taken().size() == 2u);
    CHECK(pictures.taken()[0] == std::pair<std::string, std::string>("Low_spawn", "Low"));
    CHECK(pictures.taken()[1] == std::pair<std::string, std::string>("Max_spawn", "Max"));
}

TEST("a view of any name gets its picture in the report's folder, with the characters that no file's name may hold left out") {
    const std::filesystem::path root = openProject("named");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "Dawn: harbor/2" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    game.engine().addSystem<BenchSystem>(SystemStage::Simulation, std::move(*plan), &evenFrames);
    game.run(FRAMES);

    const std::filesystem::path asked = game.engine().graphics().consumeScreenshotRequest();
    CHECK(asked == reportOf(root).parent_path() / "Low_Dawn harbor2.png");
}

TEST("a view that names no sun keeps the scene's, which a world arriving under the splash brings") {
    const std::filesystem::path root = openProject("sun");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "spawn" }, { "name": "again" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    game.engine().sceneChange().setSplashShows(true);
    game.run(FRAMES, [&game](int frame) {
        if (frame > 1) return;
        game.scene().environment().sky.sunElevation = -18.0f;
        game.engine().sceneChange().setSplashShows(false);
    });
    CHECK(bench.passed());
    CHECK(game.scene().environment().sky.sunElevation == -18.0f);
}

TEST("a view that names no place stands the camera where the game had it, though a view before it moved it") {
    const std::filesystem::path root = openProject("place");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "aside", "position": [10, 2, 10], "lookAt": [0, 1, 0] }, { "name": "spawn" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    Transform held;
    held.position = {0.0f, 1.7f, 4.0f};
    held.rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId eye = game.scene().createEntity();
    game.scene().add(eye, held);
    game.scene().add(eye, Camera{});
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    game.run(FRAMES);
    CHECK(bench.passed());
    CHECK(game.scene().get<Transform>(eye).position == held.position);
    CHECK(game.scene().get<Transform>(eye).rotation == held.rotation);
}

TEST("a bench plan that is missing, malformed or no object is refused, and the log says which, with the line of a mistake") {
    const std::filesystem::path plan = scratch() / "bench.json";
    CHECK(!Vkm::App::loadBenchPlan(plan));
    CHECK(countInLog("Bench plan: cannot open") == 1);

    writeText(plan, "{\n    \"seconds\": 1,\n    \"tiers\": [],,\n}");
    CHECK(!Vkm::App::loadBenchPlan(plan));
    CHECK(countInLog("parse error at line 3") == 1);

    writeText(plan, "[]");
    CHECK(!Vkm::App::loadBenchPlan(plan));
    CHECK(countInLog("is not a bench plan: it holds no object") == 1);
}

TEST("a bench view stands a camera that follows where the view names: the bench's camera wins") {
    const std::filesystem::path plan = openProject("bench") / "bench.json";
    writeText(
        plan,
        R"({ "warmupSeconds": 0, "seconds": 600,)"
            R"( "tiers": [{ "tier": "Low", "averageMs": 1000, "low1Ms": 1000 }],)"
            R"( "views": [{ "name": "aside", "position": [10, 2, 10], "lookAt": [0, 1, 0] }] })"
    );
    std::optional<Vkm::App::BenchPlan> loaded = Vkm::App::loadBenchPlan(plan);
    REQUIRE(loaded);

    Game game;
    const EntityId eye = addFollower(game.scene(), addTarget(game.scene()));
    // Added as vkm_runtime adds it, after the engine's systems of the same stage.
    game.engine().addSystem<Vkm::App::BenchSystem>(SystemStage::Simulation, std::move(*loaded));
    game.run(3);
    CHECK_NEAR(game.scene().get<Transform>(eye).position, glm::vec3(10.0f, 2.0f, 10.0f), 1e-5f);
}

TEST("a view is timed in the scene it names, opened for it, and a view naming none in the entry scene") {
    const std::filesystem::path root = openProject("scenes");
    Game game;
    playTwoScenes(
        game,
        root,
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "first" }, { "name": "second", "scene": "scenes/second.json" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    // For each world, its sun and the tier it came in.
    std::vector<float>       suns;
    std::vector<std::string> tiers;
    game.run(FRAMES, [&](int) {
        const std::optional<GraphicsPreset> tier = game.engine().graphics().quality(game.engine().player().settings().graphics);
        const float sun = game.scene().environment().sky.sunElevation;
        if (!suns.empty() && suns.back() == sun) return;
        suns.push_back(sun);
        tiers.push_back(tier ? Reflect::enumName(*tier) : "none");
    });
    CHECK(bench.passed());
    REQUIRE(suns == std::vector<float>({FIRST_SUN, SECOND_SUN, FIRST_SUN, SECOND_SUN}));
    // The first world came before the bench.
    CHECK(tiers[1] == "Low");
    CHECK(tiers[2] == "Max");
    CHECK(tiers[3] == "Max");
}

TEST("a bench tells the game each view it begins, once for each tier, in that view's world") {
    const std::filesystem::path root = openProject("told");
    Game game;
    playTwoScenes(
        game,
        root,
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "first" }, { "name": "second", "scene": "scenes/second.json" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    // Each view heard, with the sun of the world it was heard in.
    std::vector<std::pair<std::string, float>> heard;
    game.events().subscribe<BenchViewEvent>([&](const BenchViewEvent& told) {
        heard.emplace_back(told.view, game.scene().environment().sky.sunElevation);
    });
    game.run(FRAMES);
    CHECK(bench.passed());
    using Heard = std::vector<std::pair<std::string, float>>;
    CHECK(heard == Heard({{"first", FIRST_SUN}, {"second", SECOND_SUN}, {"first", FIRST_SUN}, {"second", SECOND_SUN}}));
}

TEST_WITH_INFO_LOG("a game that starts its level over more often than a run lasts is timed to the end, each frame in the view's scene and under its sun") {
    const std::filesystem::path root = openProject("restarts");
    constexpr float VIEW_SUN = 5.0f;
    Game game;
    playTwoScenes(
        game,
        root,
        R"({ "warmupSeconds": 0, "seconds": 0.5, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "second", "scene": "scenes/second.json", "sunElevation": 5 }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );

    constexpr int PLAYED = 20;  // Frames that a world lasts, of the 50 in a run.
    bool opened = false;
    int framesInEntry       = 0;
    int framesUnderOtherSun = 0;
    game.run(FRAMES, [&](int frame) {
        SceneChange& change = game.engine().sceneChange();
        const float sun     = game.scene().environment().sky.sunElevation;
        opened = opened || sun == SECOND_SUN;
        framesInEntry       += opened && sun == FIRST_SUN ? 1 : 0;
        framesUnderOtherSun += opened && !change.covered() && sun != VIEW_SUN ? 1 : 0;
        if (frame % PLAYED == 0) change.restart(game.scene().epoch());
    });

    CHECK(bench.passed());
    CHECK(opened);
    CHECK(framesInEntry == 0);
    CHECK(framesUnderOtherSun == 0);
    CHECK(countInLog("The game replaced the world of view 'second'") >= 2);
    const nlohmann::json row = onlyRow(root);
    CHECK_NEAR(row["averageMs"].get<float>() * row["frames"].get<float>(), 500.0f, 10.0f + 1e-1f);
}

TEST("a run is of the view's scene though its world asks for another before it shows and again in the run, and that one for another still, once or in every frame") {
    using Asks = Passer::Asks;
    for (const Asks asks : {Asks::Never, Asks::Once, Asks::InEveryFrame}) {
        const std::filesystem::path root = openProject("passing" + std::to_string(static_cast<int>(asks)));
        Game game;
        game.engine().addSystem<LoadingSystem>(SystemStage::Simulation);
        playTwoScenes(
            game,
            root,
            R"({ "warmupSeconds": 0, "seconds": 0.5, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
            R"( "views": [{ "name": "second", "scene": "scenes/second.json" }] })"
        );
        std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
        REQUIRE(plan);
        const Passer& passer     = game.engine().addSystem<Passer>(SystemStage::Simulation, asks);
        const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
            SystemStage::Simulation,
            std::move(*plan),
            &evenFrames
        );
        game.run(20 * FRAMES);

        CHECK(bench.passed());
        CHECK((passer.passed > 0) == (asks != Asks::Never));
        const nlohmann::json row = onlyRow(root);
        CHECK_NEAR(row["averageMs"].get<float>() * row["frames"].get<float>(), 500.0f, 10.0f + 1e-1f);
        CHECK(passer.shown >= row["frames"].get<int>());
    }
}

TEST("a view that names no scene is timed in the world the entry scene leads to, opened again after another view's") {
    const std::filesystem::path root = openProject("leading");
    Game game;
    playTwoScenes(
        game,
        root,
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 },)"
        R"( { "tier": "Max", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "spawn" }, { "name": "second", "scene": "scenes/second.json" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    // The world of the entry scene asks for the other one in its first frame.
    uint64_t led = 0;
    int leads    = 0;
    game.run(FRAMES, [&](int) {
        const uint64_t world = game.scene().epoch();
        if (game.scene().environment().sky.sunElevation != FIRST_SUN || world == led) return;
        led = world;
        ++leads;
        game.engine().sceneChange().load("scenes/second.json", world);
    });
    CHECK(bench.passed());
    CHECK(leads == 2);
    CHECK(rowsOf(root).size() == 4u);
}

TEST("a view whose scene does not come fails the bench, and says which") {
    const std::filesystem::path root = openProject("lost");
    writeText(
        root / "bench.json",
        R"({ "warmupSeconds": 0, "seconds": 0, "tiers": [{ "tier": "Low", "averageMs": 100, "low1Ms": 100 }],)"
        R"( "views": [{ "name": "lost", "scene": "scenes/missing.json" }] })"
    );
    std::optional<BenchPlan> plan = Vkm::App::loadBenchPlan(root / "bench.json");
    REQUIRE(plan);

    Game game;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        std::move(*plan),
        &evenFrames
    );
    game.run(FRAMES);
    CHECK(!bench.passed());
    CHECK(countInLog("The bench could not time view 'lost': its scene 'scenes/missing.json' did not load") == 1);
}

TEST("a bench times the game as played: a menu that pauses it is closed, so its world runs") {
    const std::filesystem::path root = openProject("menu");
    Game game;
    const EntityId menu = UI::canvas(game.scene(), "Main Menu");
    game.scene().get<UICanvas>(menu).pausesGame = true;
    const BenchSystem& bench = game.engine().addSystem<BenchSystem>(
        SystemStage::Simulation,
        planOf(root, 0.0f),
        &evenFrames
    );

    // Were the world paused by its host, the pause would not be the menu's.
    game.run(FRAMES, [&game](int frame) {
        if (frame == 1) game.clock().setPaused(false);
    });
    CHECK(bench.passed());
    CHECK(game.scene().has<Hidden>(menu));
    CHECK(!game.clock().isStopped());
}
