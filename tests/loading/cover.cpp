// The frame's one cover: a frame is covered as the loading screen shows it, for the engine and the backend alike. What lifts it: the stages of the world's arrival, which no count, minimized window or time stands for, and a load that fails, which changes nothing.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/frame/arrival_stages.h"
#include "core/frame/asset_loads.h"
#include "core/frame/loading_frame.h"
#include "core/frame/scene_change.h"
#include "core/host_chrome.h"
#include "ecs/scene.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/loading/loading_system.h"
#include "system/render/render_view.h"
#include "system/script/behavior.h"
#include "system/script/behavior_system.h"
#include "system/script/behaviors.h"
#include "system/terrain/terrain_chunks.h"

#include "harness/check.h"
#include "harness/fields.h"
#include "harness/workers.h"
#include "harness/world.h"
#include "loading/drawn_world.h"

namespace LoadingCover {

using namespace Vkm::Engine;

class Asker : public Behavior<Asker> {
    public:
        void onStart() override {
            TextureAsset texture;
            texture.loading = true;
            asked = resources().add(std::move(texture), "asked");
        }

    public:
        TextureHandle asked;
};

class Seeker : public Behavior<Seeker> {
    public:
        void onStart() override {
            ++started;
            if (!wanted.empty()) loadScene(wanted);
        }
        void onUpdate(float) override {
            ++updated;
            if (restless) loadScene(wanted);
        }
        void onDestroy() override { ++ended; }

    public:
        std::string wanted;
        bool        restless = false;
        int         started  = 0;
        int         updated  = 0;
        int         ended    = 0;
};

class LastAsker : public Behavior<LastAsker> {
    public:
        void onDestroy() override {
            ++left;
            loadScene("scenes/next.json");
        }

    public:
        static inline int left = 0;
};

} // namespace LoadingCover

VKM_BEHAVIOR(::LoadingCover::Asker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::LoadingCover::Seeker)
VKM_REFLECT_END()

VKM_BEHAVIOR(::LoadingCover::LastAsker)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using LoadingCover::Asker;
using LoadingCover::LastAsker;
using LoadingCover::Seeker;

namespace {

using Stage = ArrivalStages::Stage;

constexpr uint32_t TICKS = 10;   // A second's ticks: a frame of them lasts a second on the pinned clock.
constexpr int      MOST  = 100;  // Frames a world is seen to wait at most; it only stops a hang.

// Stepped, so the frame lasts its ticks' time.
void beginFrame(World& frame, int steps) {
    frame.clock.setPaused(true);
    frame.clock.requestStep(steps);
    frame.clock.beginFrame();
    while (frame.clock.consumeFixedStep()) {}
}

void secondOf(World& frame) {
    beginFrame(frame, TICKS);
    frame.sceneChange.update(frame.ctx);
}

enum class Stands { Host, Game, Menu, TimeScale, HostScale };

void stand(Clock& clock, Stands why) {
    switch (why) {
        case Stands::Host:      clock.setPaused(true); return;
        case Stands::Game:      clock.setGamePaused(true); return;
        case Stands::Menu:      clock.setMenuShown(true); return;
        case Stands::TimeScale: clock.setTimeScale(0.0f); return;
        case Stands::HostScale: clock.setHostScale(0.0f); return;
    }
}

void standingFrame(World& frame, BehaviorSystem& behaviors, bool waits) {
    frame.clock.beginFrame();
    frame.clock.setWorldWaiting(waits);
    REQUIRE(!frame.clock.consumeFixedStep());
    behaviors.update(frame.ctx);
    frame.sceneChange.update(frame.ctx);
}

// The frame's end, its work given no time: a step of a scene's build at the most.
void endFrame(World& frame) {
    frame.work.beginFrame(std::chrono::steady_clock::now(), NO_TIME_REFRESH, frame.sceneChange.covered());
    frame.sceneChange.update(frame.ctx);
}

void runningFrame(World& frame, BehaviorSystem& behaviors) {
    beginFrame(frame, 1);
    behaviors.update(frame.ctx);
    endFrame(frame);
}

// Let a worker that reads a file do it.
void rest() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

void saveWorld(const std::filesystem::path& root, const std::string& name, int entities) {
    Scene scene;
    for (int i = 0; i < entities; ++i) scene.createEntity();
    REQUIRE(SceneSerializer::save(scene, ResourceManager{}, (root / Roots::Folder::scenes / name).string()));
}

std::vector<std::string> lostScenes(const std::filesystem::path& root) {
    const std::filesystem::path folder = root / Roots::Folder::scenes;
    writeText(folder / "torn.json", "{ this is not json");
    writeText(folder / "other.json", R"({"version": 1})");
    writeText(folder / "drifted.json", R"({"version": 1, "entities": [
        {"id": 1, "components": {"Name": {"value": "first"}}},
        {"id": 2, "components": {"Light": {"intensity": "bright"}}}]})");
    return {"scenes/none.json", "scenes", "scenes/torn.json", "scenes/other.json", "scenes/drifted.json"};
}

constexpr const char* FAILED = "failed to load; staying in the current one";

// As the backend reads the cover, off the screens the view hands on.
bool viewCovers(const World& frame) {
    RenderView view;
    view.loading = frame.ctx.loading;
    view.splash  = frame.ctx.splash;
    return view.loadingCovers() || view.splashShows();
}

struct Arrived : DrawnWorld {
    Arrived() {
        clock.setTickRate(TICKS);
        sceneChange.coverUntilReady();
        // The frame it is put in place in, and one of its own, with a tick.
        for (int i = 0; i < 2; ++i) secondOf(*this);
        REQUIRE(sceneChange.arriving() != nullptr);
        REQUIRE(sceneChange.arriving()->stage() == Stage::Uploads);
    }
};

TextureHandle addLoading(ResourceManager& resources, const std::string& name) {
    TextureAsset texture;
    texture.loading = true;
    return resources.add(std::move(texture), name);
}

void land(ResourceManager& resources, TextureHandle texture) {
    resources.edit(texture).loading = false;
    resources.commit(texture);
}

} // namespace

TEST("a frame is covered as the loading screen shows it: from the first it draws after the ask, through the one the world is ready on, and not the one it fades on") {
    DrawnWorld frame;
    LoadingSystem screen;

    // A world built in code after the screen has said the frame shows the world, as a behavior asks for one.
    beginFrame(frame, 1);
    screen.update(frame.ctx);
    frame.sceneChange.coverUntilReady();
    CHECK(!frame.sceneChange.covered());
    CHECK(!viewCovers(frame));
    frame.sceneChange.update(frame.ctx);

    for (int i = 0; i < 3; ++i) {
        beginFrame(frame, 1);
        screen.update(frame.ctx);
        CHECK(frame.sceneChange.covered());
        CHECK(viewCovers(frame));
        // The renderer's stages close in the last of them.
        if (i == 2) frame.sceneChange.arriving()->finish();
        frame.sceneChange.update(frame.ctx);
        // As the frame is shown, whatever the update found.
        CHECK(frame.sceneChange.covered());
        CHECK(frame.sceneChange.arrival().waiting() == (i < 2));
    }

    beginFrame(frame, 1);
    screen.update(frame.ctx);
    CHECK(frame.ctx.loading->isShowing());
    CHECK(!frame.sceneChange.covered());
    CHECK(!viewCovers(frame));
}

TEST("a world is shown once it has run a tick and what it loaded in that tick is in, and one whose time stands waits for a frame of its own and no tick") {
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    // Its colliders are not made yet, so no tick of it runs (ticksWait).
    frame.clock.setWorldWaiting(true);
    frame.sceneChange.coverUntilReady();
    for (int i = 0; i < MOST; ++i) {
        frame.clock.beginFrame();
        REQUIRE(!frame.clock.consumeFixedStep());
        frame.sceneChange.update(frame.ctx);
        CHECK(frame.sceneChange.arrival().waiting());
    }

    frame.clock.setWorldWaiting(false);
    frame.clock.requestStep();
    frame.clock.beginFrame();
    REQUIRE(frame.clock.consumeFixedStep());
    const TextureHandle asked = addLoading(frame.resources, "asked");
    frame.sceneChange.update(frame.ctx);
    CHECK(frame.sceneChange.arrival().waiting());
    land(frame.resources, asked);
    frame.sceneChange.update(frame.ctx);
    CHECK(!frame.sceneChange.arrival().waiting());

    World standing;
    standing.ctx.loading = &screen;
    standing.clock.setPaused(true);
    standing.sceneChange.coverUntilReady();
    standing.sceneChange.update(standing.ctx);
    CHECK(standing.sceneChange.arrival().waiting());
    // Its first frame asks for what it names, as the renderer does for its sky's image.
    const TextureHandle named = addLoading(standing.resources, "named");
    standing.sceneChange.update(standing.ctx);
    CHECK(standing.sceneChange.arrival().waiting());
    land(standing.resources, named);
    standing.sceneChange.update(standing.ctx);
    CHECK(!standing.sceneChange.arrival().waiting());
}

TEST("a world whose time stands is shown once its behaviors have started and what they loaded then is in, however long they wait to start, and one its host holds still, where none starts, waits for none") {
    for (const Stands why : {Stands::Host, Stands::Game, Stands::Menu, Stands::TimeScale, Stands::HostScale}) {
        World frame;
        BehaviorSystem behaviors;
        behaviors.init(frame.ctx);
        Asker& asker = addBehavior<Asker>(frame.scene, frame.scene.createEntity());
        stand(frame.clock, why);
        frame.sceneChange.coverUntilReady();

        // What its colliders are made of is not there.
        for (int i = 0; i < 10; ++i) standingFrame(frame, behaviors, true);
        CHECK(!asker.asked);
        const bool starts = why != Stands::Host;
        CHECK(frame.sceneChange.arrival().waiting() == starts);

        for (int i = 0; i < 10; ++i) standingFrame(frame, behaviors, false);
        CHECK(static_cast<bool>(asker.asked) == starts);
        CHECK(frame.sceneChange.arrival().waiting() == starts);
        if (starts) {
            land(frame.resources, asker.asked);
            standingFrame(frame, behaviors, false);
            CHECK(!frame.sceneChange.arrival().waiting());
        }
        behaviors.shutdown(frame.ctx);
    }
}

TEST("a world put in the place of one that is coming up comes up from the first stage, whichever stage that one had come to") {
    for (int at = static_cast<int>(Stage::Uploads); at < static_cast<int>(Stage::Over); ++at) {
        Arrived frame;
        frame.bringTo(static_cast<Stage>(at));
        frame.scene.clear();
        frame.sceneChange.update(frame.ctx);
        REQUIRE(frame.sceneChange.arriving() != nullptr);
        CHECK(frame.sceneChange.arriving()->stage() == Stage::Begun);
        // A frame of its own, with a tick.
        secondOf(frame);
        CHECK(frame.sceneChange.arriving()->stage() == Stage::Uploads);
        CHECK(frame.sceneChange.arrival().waiting());
    }
}

TEST("a world that loads another texture in every frame is waited for until those it had are in") {
    DrawnWorld frame;
    frame.clock.setPaused(true);
    const TextureHandle first = addLoading(frame.resources, "had");
    frame.sceneChange.coverUntilReady();
    int asked = 0;
    const auto ask = [&] { addLoading(frame.resources, "asked:" + std::to_string(asked++)); };
    // The frame it is put in place in.
    frame.sceneChange.update(frame.ctx);
    for (int i = 0; i < 10; ++i) {
        frame.sceneChange.update(frame.ctx);
        CHECK(frame.sceneChange.arriving()->stage() == Stage::Loads);
        CHECK(frame.sceneChange.arriving()->left() == 1);
        ask();
    }
    land(frame.resources, first);
    ask();
    frame.sceneChange.update(frame.ctx);
    CHECK(frame.sceneChange.arriving()->stage() == Stage::Uploads);
    CHECK(assetsLoading(frame.resources) == static_cast<size_t>(asked));
}

TEST("a world whose terrain is given another grid in every frame comes up once as much is made as it owed") {
    Game game;
    ResourceManager& resources = game.resources();
    // More chunks than one, so a frame begins some of a ground and never ends it.
    const TerrainHandle field = resources.add(flat(4 * TerrainChunks::CELLS + 1, 64.0f), "test:field");
    addGround(game.scene(), field);
    SceneChange& change = game.engine().sceneChange();
    change.coverUntilReady();
    // No chunk lands in the frame that begins it, however fast the workers are.
    std::optional<HeldWorkers> held(std::in_place);
    int regridded = 0;
    const int up = game.runUntil(10000, [&](int) {
        held.reset();
        resources.edit(field).size += 1.0f;
        resources.commit(field);
        held.emplace();
        ++regridded;
        return !change.covered();
    });
    std::printf("  up in frame %d\n", up);
    CHECK(up > 1);
    CHECK(regridded >= up);
}

TEST("a world keeps its screen however long a stage takes") {
    Arrived frame;
    frame.bringTo(Stage::Warming, 7);
    for (int i = 0; i < MOST; ++i) secondOf(frame);
    CHECK(frame.sceneChange.arrival().waiting());
    CHECK(frame.sceneChange.covered());
}

TEST("a world that asks as it starts for a scene that does not load, in whichever way, starts once and is shown") {
    const std::filesystem::path root = openProject();
    for (const std::string& lost : lostScenes(root)) {
        World frame;
        LoadingFrame screen;
        frame.ctx.loading = &screen;
        BehaviorSystem behaviors;
        behaviors.init(frame.ctx);
        Seeker& seeker = addBehavior<Seeker>(frame.scene, frame.scene.createEntity());
        seeker.wanted = lost;
        frame.sceneChange.coverUntilReady();
        const int      failed = countInLog(FAILED);
        const uint64_t world  = frame.scene.epoch();

        int frames = 0;
        const auto shown = [&] {
            runningFrame(frame, behaviors);
            ++frames;
            return !frame.sceneChange.arrival().waiting();
        };
        WAIT_FOR(shown());
        std::printf("  %s: shown after %d frames\n", lost.c_str(), frames);
        CHECK(frame.scene.epoch() == world);
        CHECK(countInLog(FAILED) == failed + 1);
        for (int i = 0; i < 10; ++i) runningFrame(frame, behaviors);
        CHECK(!frame.sceneChange.arrival().waiting());
        CHECK(seeker.started == 1);
        CHECK(seeker.ended == 0);
        CHECK(seeker.updated == frames + 10);
        behaviors.shutdown(frame.ctx);
    }
}

TEST("a world that asks in every frame for a scene that does not load runs on, hidden for the one time it is read") {
    const std::filesystem::path root = openProject();
    for (const std::string& lost : lostScenes(root)) {
        World frame;
        LoadingFrame screen;
        frame.ctx.loading = &screen;
        BehaviorSystem behaviors;
        behaviors.init(frame.ctx);
        Seeker& seeker = addBehavior<Seeker>(frame.scene, frame.scene.createEntity());
        runningFrame(frame, behaviors);
        REQUIRE(!frame.sceneChange.arrival().waiting());

        seeker.wanted   = lost;
        seeker.restless = true;
        const int failed = countInLog(FAILED);
        const auto failedOnce = [&] {
            runningFrame(frame, behaviors);
            CHECK(frame.sceneChange.replacing() == (countInLog(FAILED) == failed));
            return countInLog(FAILED) != failed;
        };
        WAIT_FOR(failedOnce());
        for (int i = 0; i < 20; ++i) {
            runningFrame(frame, behaviors);
            CHECK(!frame.sceneChange.covered());
            CHECK(!frame.sceneChange.replacing());
            rest();
        }
        CHECK(countInLog(FAILED) == failed + 1);
        CHECK(seeker.started == 1);
        CHECK(seeker.ended == 0);
        behaviors.shutdown(frame.ctx);
    }
}

TEST("a world in which a load fails in every frame comes up all the same") {
    openProject();
    // No loading screen draws, so a load asked in a frame fails in it.
    World frame;
    frame.clock.setPaused(true);
    frame.sceneChange.coverUntilReady();
    for (int i = 0; i < 3; ++i) {
        frame.sceneChange.load("scenes/none" + std::to_string(i) + ".json", frame.scene.epoch());
        frame.sceneChange.update(frame.ctx);
    }
    CHECK(countInLog(FAILED) == 3);
    CHECK(!frame.sceneChange.arrival().waiting());
}

TEST("a scene asked for after others failed is covered from the ask until its world is in place, and each that failed is read once, whichever is asked for last") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "next.json", 1);
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    const uint64_t old = frame.scene.epoch();
    const auto bothFailed = [&] {
        // In turn, each once the one before it has failed.
        frame.sceneChange.load(countInLog(FAILED) == 0 ? "scenes/none.json" : "scenes/neither.json", old);
        endFrame(frame);
        return countInLog(FAILED) >= 2;
    };
    WAIT_FOR(bothFailed());
    REQUIRE(countInLog(FAILED) == 2);
    const auto askLost = [&] {
        frame.sceneChange.load("scenes/none.json", old);
        // Spelled as this system spells a path, it is the same scene.
        frame.sceneChange.load((std::filesystem::path("scenes") / "none.json").make_preferred().string(), old);
        frame.sceneChange.load((root / "scenes/neither.json").string(), old);
    };
    for (int i = 0; i < 10; ++i) {
        askLost();
        CHECK(!frame.sceneChange.covered());
        endFrame(frame);
    }

    int covered = 0;
    frame.sceneChange.load("scenes/next.json", old);
    const auto replaced = [&] {
        // Nothing asks for them, so the load in flight goes on.
        askLost();
        CHECK(frame.sceneChange.covered());
        CHECK(frame.sceneChange.replacing());
        ++covered;
        endFrame(frame);
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
    CHECK(frame.scene.entityCount() == 1u);
    CHECK(covered > static_cast<int>(SceneChange::COVERED_FRAMES));
    CHECK(countInLog(FAILED) == 2);
}

TEST("a scene asked for by no name in every frame hides nothing, is said once a world, and leaves what else is asked for to come") {
    saveWorld(openProject(), "next.json", 1);
    constexpr const char* NAMELESS = "asked for by no name";
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    const uint64_t old = frame.scene.epoch();
    for (int i = 0; i < 10; ++i) {
        frame.sceneChange.load("", old);
        CHECK(!frame.sceneChange.covered());
        CHECK(!frame.sceneChange.replacing());
        endFrame(frame);
    }
    CHECK(countInLog(NAMELESS) == 1);

    frame.sceneChange.load("scenes/next.json", old);
    const auto replaced = [&] {
        frame.sceneChange.load("", old);
        CHECK(frame.sceneChange.covered());
        endFrame(frame);
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
    CHECK(frame.scene.entityCount() == 1u);
    CHECK(countInLog(NAMELESS) == 1);

    std::vector<SceneChange::OpenEnd> heard;
    frame.sceneChange.open("", frame.scene.epoch(), [&](FrameContext&, SceneChange::OpenEnd end) { heard.push_back(end); });
    CHECK(!frame.sceneChange.replacing());
    endFrame(frame);
    CHECK(heard == std::vector<SceneChange::OpenEnd>{SceneChange::OpenEnd::Failed});
    CHECK(countInLog(NAMELESS) == 2);
}

TEST("a world stays covered as a load fails, while an open that lost its turn to it is asked for again") {
    saveWorld(openProject(), "level.json", 1);
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    const uint64_t old = frame.scene.epoch();
    const SceneChange::Opened again = [old](FrameContext& ctx, SceneChange::OpenEnd end) {
        if (end == SceneChange::OpenEnd::GivenUp) ctx.sceneChange.open("scenes/level.json", old, {});
    };
    const auto replaced = [&] {
        frame.sceneChange.open("scenes/level.json", old, again);
        // After it, so it wins until it has failed.
        frame.sceneChange.load("scenes/none.json", old);
        endFrame(frame);
        CHECK(frame.sceneChange.covered());
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
    CHECK(countInLog(FAILED) == 1);
    CHECK(frame.scene.entityCount() == 1u);
}

TEST("a restart whose scene no longer loads is read once, and the next does nothing and covers nothing") {
    const std::filesystem::path root = openProject();
    // The scene a game's load brought, and the one the host opened.
    for (const bool loaded : {true, false}) {
        saveWorld(root, "level.json", 1);
        World frame;
        const int failed = countInLog(FAILED);
        if (loaded) frame.sceneChange.load("scenes/level.json", frame.scene.epoch());
        else        frame.sceneChange.open("scenes/level.json", frame.scene.epoch(), [](FrameContext&, SceneChange::OpenEnd) {});
        for (int i = 0; i < 3; ++i) secondOf(frame);
        REQUIRE(!frame.sceneChange.arrival().waiting());
        std::filesystem::remove(root / Roots::Folder::scenes / "level.json");

        LoadingFrame screen;
        frame.ctx.loading    = &screen;
        const uint64_t world = frame.scene.epoch();
        const auto failedOnce = [&] {
            frame.sceneChange.restart(world);
            endFrame(frame);
            return countInLog(FAILED) != failed;
        };
        WAIT_FOR(failedOnce());
        for (int i = 0; i < 10; ++i) {
            frame.sceneChange.restart(world);
            endFrame(frame);
            CHECK(!frame.sceneChange.replacing());
            rest();
        }
        CHECK(countInLog(FAILED) == failed + 1);
        CHECK(frame.scene.epoch() == world);
    }
}

TEST("a scene that failed for a world's game is read again as a host opens it and for the next world's game, and a host's own open that failed is no reason not to read it") {
    const std::filesystem::path root = openProject();
    // With no loading screen a load ends in the frame that takes it.
    World frame;
    const auto mend  = [&] { saveWorld(root, "level.json", 1); };
    const auto tear  = [&] { writeText(root / Roots::Folder::scenes / "level.json", "{ torn"); };
    const auto loads = [&] {
        const uint64_t old = frame.scene.epoch();
        frame.sceneChange.load("scenes/level.json", old);
        frame.sceneChange.update(frame.ctx);
        return frame.scene.epoch() != old;
    };
    const auto opens = [&] {
        const uint64_t old = frame.scene.epoch();
        frame.sceneChange.open("scenes/level.json", old, [](FrameContext&, SceneChange::OpenEnd) {});
        frame.sceneChange.update(frame.ctx);
        return frame.scene.epoch() != old;
    };
    tear();
    CHECK(!opens());
    mend();
    CHECK(loads());

    tear();
    CHECK(!loads());
    mend();
    CHECK(!loads());
    CHECK(opens());

    tear();
    CHECK(!loads());
    mend();
    // Another world in its place, as Stop and Play put one.
    frame.scene.clear();
    CHECK(loads());
}

TEST("a world an answer to a given-up open asks for is covered from then, no other ask there") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "level.json", 1);
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    const uint64_t old = frame.scene.epoch();
    // A quit its host goes on after gives the open up.
    frame.sceneChange.setQuitHandler([] {});
    bool given = false;
    frame.sceneChange.open("scenes/level.json", old, [&](FrameContext& ctx, SceneChange::OpenEnd end) {
        given = end == SceneChange::OpenEnd::GivenUp;
        ctx.sceneChange.load("scenes/level.json", old);
    });
    frame.sceneChange.quit();
    const auto replaced = [&] {
        endFrame(frame);
        CHECK(given);
        CHECK(frame.sceneChange.covered());
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
    CHECK(frame.scene.entityCount() == 1u);
}

TEST("what a world asks as it ends goes with it, and covers nothing of the one that came") {
    saveWorld(openProject(), "next.json", 1);
    World frame;
    BehaviorSystem behaviors;
    behaviors.init(frame.ctx);
    addBehavior<LastAsker>(frame.scene, frame.scene.createEntity());
    runningFrame(frame, behaviors);
    const uint64_t old = frame.scene.epoch();
    frame.sceneChange.load("scenes/next.json", old);
    runningFrame(frame, behaviors);
    CHECK(frame.scene.epoch() != old);
    CHECK(LastAsker::left == 1);
    CHECK(!frame.sceneChange.replacing());
    behaviors.shutdown(frame.ctx);
}

TEST("a scene on its way in comes though its game asks in every frame for a quit that the host answers itself") {
    saveWorld(openProject(), "level.json", 1);
    World frame;
    LoadingFrame screen;
    frame.ctx.loading = &screen;
    frame.sceneChange.setQuitHandler([] {});
    const uint64_t old = frame.scene.epoch();
    frame.sceneChange.load("scenes/level.json", old);
    endFrame(frame);
    const auto replaced = [&] {
        frame.sceneChange.quit();
        endFrame(frame);
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
    CHECK(frame.scene.entityCount() == 1u);
}

TEST("a restart of a world that a host opened is the handler's where there is one, and of one that a game's load brought the file's") {
    saveWorld(openProject(), "level.json", 1);
    World frame;
    int restarts = 0;
    frame.sceneChange.setRestartHandler([&] { ++restarts; });
    const auto restarted = [&] {
        const uint64_t old = frame.scene.epoch();
        frame.sceneChange.restart(old);
        frame.sceneChange.update(frame.ctx);
        return frame.scene.epoch() != old;
    };
    frame.sceneChange.open("scenes/level.json", frame.scene.epoch(), [](FrameContext&, SceneChange::OpenEnd) {});
    frame.sceneChange.update(frame.ctx);
    CHECK(!restarted());
    CHECK(restarts == 1);
    frame.sceneChange.load("scenes/level.json", frame.scene.epoch());
    frame.sceneChange.update(frame.ctx);
    CHECK(restarted());
    CHECK(restarts == 1);
}

TEST("a world's file read for long is waited for, and another asked in its place is waited for in its turn") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "first.json", 1);
    saveWorld(root, "next.json", 1);

    DrawnWorld frame;
    frame.clock.setTickRate(TICKS);
    const uint64_t old = frame.scene.epoch();
    {
        HeldWorkers held;
        frame.sceneChange.load("scenes/first.json", old);
        for (int i = 0; i < MOST; ++i) secondOf(frame);
        frame.sceneChange.load("scenes/next.json", old);
        for (int i = 0; i < MOST; ++i) secondOf(frame);
        CHECK(frame.scene.epoch() == old);
        CHECK(frame.sceneChange.arrival().stage == Arrival::Stage::Expected);
    }
    const auto replaced = [&] {
        frame.work.beginFrame(std::chrono::steady_clock::now(), 0.0f, frame.sceneChange.covered());
        frame.sceneChange.update(frame.ctx);
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());
}
