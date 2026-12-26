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

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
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
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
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
            asked           = resources().add(std::move(texture), "asked");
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
    beginWork(frame);
    frame.sceneChange.update(frame);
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
    behaviors.update(frame);
    frame.sceneChange.update(frame);
}

// The frame's end, its work given no time: a step of a scene's build at the most.
void endFrame(World& frame) {
    beginWork(frame, NO_TIME_REFRESH);
    frame.sceneChange.update(frame);
}

void runningFrame(World& frame, BehaviorSystem& behaviors) {
    beginFrame(frame, 1);
    behaviors.update(frame);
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

constexpr const char* FAILED   = "failed to load; staying in the current one";
constexpr const char* NAMELESS = "asked for by no name";

// As the backend reads the cover, off the screens the view hands on.
bool viewCovers(const World& frame) {
    RenderView view;
    view.loading = frame.loading;
    view.splash  = frame.splash;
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
    screen.update(frame);
    frame.sceneChange.coverUntilReady();
    CHECK(!frame.sceneChange.covered());
    CHECK(!viewCovers(frame));
    frame.sceneChange.update(frame);

    for (int i = 0; i < 3; ++i) {
        beginFrame(frame, 1);
        screen.update(frame);
        CHECK(frame.sceneChange.covered());
        CHECK(viewCovers(frame));
        // The renderer's stages close in the last of them.
        if (i == 2) frame.sceneChange.arriving()->finish();
        frame.sceneChange.update(frame);
        // As the frame is shown, whatever the update found.
        CHECK(frame.sceneChange.covered());
        CHECK(frame.sceneChange.arrival().waiting() == (i < 2));
    }

    beginFrame(frame, 1);
    screen.update(frame);
    CHECK(frame.loading->isShowing());
    CHECK(!frame.sceneChange.covered());
    CHECK(!viewCovers(frame));
}

TEST("a world is shown once it has run and what it loaded by then is in, also where no screen draws") {
    struct Host {
        const char* name;
        bool        screened;
        bool        failing;  // Whether a scene is asked for in every frame that is not there.
    };
    openProject();
    int asked = 0;
    for (const Host& host : {Host{"behind a screen", true, false}, Host{"with no screen", false, false}, Host{"with a load that fails in every frame", false, true}}) {
        std::printf("  %s\n", host.name);
        World frame;
        LoadingFrame screen;
        if (host.screened) frame.loading = &screen;
        const auto shown = [&] {
            // With no screen it fails in the frame that asks.
            if (host.failing) frame.sceneChange.load("scenes/none" + std::to_string(asked++) + ".json", frame.scene.epoch());
            frame.sceneChange.update(frame);
            CHECK(frame.sceneChange.covered() == frame.sceneChange.arrival().waiting());
            return !frame.sceneChange.arrival().waiting();
        };
        // Its colliders are not made yet, so no tick of it runs (ticksWait).
        frame.clock.setWorldWaiting(true);
        frame.sceneChange.coverUntilReady();
        for (int i = 0; i < MOST; ++i) {
            frame.clock.beginFrame();
            REQUIRE(!frame.clock.consumeFixedStep());
            CHECK(!shown());
        }

        frame.clock.setWorldWaiting(false);
        frame.clock.requestStep();
        frame.clock.beginFrame();
        REQUIRE(frame.clock.consumeFixedStep());
        const TextureHandle loaded = addLoading(frame.resources, "loaded");
        CHECK(!shown());
        land(frame.resources, loaded);
        CHECK(shown());
    }

    // Its behaviors start where its time stands too, but not where its host holds it still.
    for (const Stands why : {Stands::Host, Stands::Game, Stands::Menu, Stands::TimeScale, Stands::HostScale}) {
        std::printf("  time stands: %d\n", static_cast<int>(why));
        World frame;
        BehaviorSystem behaviors;
        behaviors.init(frame);
        Asker& asker = addBehavior<Asker>(frame.scene, frame.scene.createEntity());
        stand(frame.clock, why);
        frame.sceneChange.coverUntilReady();
        const auto waits = [&](bool collidersWait) {
            standingFrame(frame, behaviors, collidersWait);
            return frame.sceneChange.arrival().waiting();
        };
        CHECK(waits(true));
        // Its first frame asks for what it names, as the renderer does for its sky's image.
        const TextureHandle named = addLoading(frame.resources, "named");
        CHECK(waits(true));
        land(frame.resources, named);

        const bool starts = why != Stands::Host;
        for (int i = 0; i < 10; ++i) CHECK(waits(true) == starts);
        CHECK(!asker.asked);
        for (int i = 0; i < 10; ++i) CHECK(waits(false) == starts);
        CHECK(static_cast<bool>(asker.asked) == starts);
        if (starts) {
            land(frame.resources, asker.asked);
            CHECK(!waits(false));
        }
        behaviors.shutdown(frame);
    }
}

TEST("a world put in the place of one that is coming up comes up from the first stage, whichever stage that one had come to") {
    for (int at = static_cast<int>(Stage::Uploads); at < static_cast<int>(Stage::Over); ++at) {
        Arrived frame;
        frame.bringTo(static_cast<Stage>(at));
        frame.scene.clear();
        frame.sceneChange.update(frame);
        REQUIRE(frame.sceneChange.arriving() != nullptr);
        CHECK(frame.sceneChange.arriving()->stage() == Stage::Begun);
        // A frame of its own, with a tick.
        secondOf(frame);
        CHECK(frame.sceneChange.arriving()->stage() == Stage::Uploads);
        CHECK(frame.sceneChange.arrival().waiting());
    }
}

TEST("a world that is given more to load in every frame is shown once what it had as it came is in") {
    Game game;
    ResourceManager& resources = game.resources();
    const TextureHandle had    = addLoading(resources, "had");
    // More chunks than one, so a frame begins some of a ground and never ends it.
    const TerrainHandle field = resources.add(flat(4 * TerrainChunks::CELLS + 1, 64.0f), "test:field");
    addGround(game.scene(), field);
    SceneChange& change = game.engine().sceneChange();
    change.coverUntilReady();
    const auto stage = [&] { return change.arriving() ? change.arriving()->stage() : Stage::Over; };

    // No chunk lands in the frame that begins it, however fast the workers are.
    std::optional<HeldWorkers> held(std::in_place);
    int waited = 0;
    const int up = game.runUntil(10000, [&](int frame) {
        if (stage() == Stage::Loads && ++waited == 10) land(resources, had);
        // The stage waits for the loads that were there as it opened.
        if (waited > 0) addLoading(resources, "asked:" + std::to_string(frame));
        held.reset();
        resources.edit(field).size += 1.0f;
        resources.commit(field);
        held.emplace();
        return !change.covered();
    });
    std::printf("  up in frame %d\n", up);
    CHECK(waited >= 10);
    CHECK(up > 0);
    CHECK(stage() == Stage::Over);
}

TEST("a game that asks for a scene that does not load plays on, and the next scene that it asks for comes") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "next.json", 1);
    const std::vector<std::string> lost = lostScenes(root);
    for (size_t i = 0; i < lost.size(); ++i) {
        const std::string& first  = lost[i];
        const std::string& second = lost[(i + 1) % lost.size()];
        std::printf("  %s, then %s\n", first.c_str(), second.c_str());
        World frame;
        LoadingFrame screen;
        frame.loading = &screen;
        BehaviorSystem behaviors;
        behaviors.init(frame);
        Seeker& seeker = addBehavior<Seeker>(frame.scene, frame.scene.createEntity());
        const uint64_t world = frame.scene.epoch();
        const int failed   = countInLog(FAILED);
        const int nameless = countInLog(NAMELESS);
        int frames = 0;
        const auto play = [&] {
            runningFrame(frame, behaviors);
            ++frames;
        };

        // Asked for once, as the world starts.
        seeker.wanted = first;
        frame.sceneChange.coverUntilReady();
        const auto shown = [&] {
            play();
            return !frame.sceneChange.arrival().waiting();
        };
        WAIT_FOR(shown());
        CHECK(countInLog(FAILED) == failed + 1);

        // Asked for in every frame, which hides the world for the one time that it is read.
        seeker.wanted   = second;
        seeker.restless = true;
        const auto secondFailed = [&] {
            play();
            CHECK(frame.sceneChange.replacing() == (countInLog(FAILED) == failed + 1));
            return countInLog(FAILED) > failed + 1;
        };
        WAIT_FOR(secondFailed());
        const auto askAgain = [&] {
            // Spelled as this system spells a path, and from the disk's root, it is the same scene.
            frame.sceneChange.load(std::filesystem::path(first).make_preferred().string(), world);
            frame.sceneChange.load((root / first).string(), world);
            frame.sceneChange.load("", world);
        };
        for (int j = 0; j < 20; ++j) {
            askAgain();
            CHECK(!frame.sceneChange.covered());
            CHECK(!frame.sceneChange.replacing());
            play();
            rest();
        }
        CHECK(!frame.sceneChange.covered());
        CHECK(seeker.started == 1);
        CHECK(seeker.ended == 0);
        CHECK(seeker.updated == frames);
        CHECK(frame.scene.epoch() == world);

        // Whatever is asked for after it, the scene that loads comes.
        frame.sceneChange.load("scenes/next.json", world);
        const auto replaced = [&] {
            askAgain();
            CHECK(frame.sceneChange.covered());
            CHECK(frame.sceneChange.replacing());
            runningFrame(frame, behaviors);
            return frame.scene.epoch() != world;
        };
        WAIT_FOR(replaced());
        CHECK(frame.scene.entityCount() == 1u);
        CHECK(countInLog(FAILED) == failed + 2);
        CHECK(countInLog(NAMELESS) == nameless + 1);
        behaviors.shutdown(frame);
    }

        seeker.restless = true;
        };
            CHECK(!frame.sceneChange.covered());
            CHECK(!frame.sceneChange.replacing());
            rest();
        }
        CHECK(seeker.started == 1);
        CHECK(seeker.ended == 0);


        CHECK(!frame.sceneChange.replacing());
        endFrame(frame);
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
        frame.sceneChange.update(frame);
        return frame.scene.epoch() != old;
    };
    const auto opens = [&] {
        const uint64_t old = frame.scene.epoch();
        frame.sceneChange.open("scenes/level.json", old, [](FrameContext&, SceneChange::OpenEnd) {});
        frame.sceneChange.update(frame);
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

TEST("what a world asks as it ends goes with it, and covers nothing of the one that came") {
    saveWorld(openProject(), "next.json", 1);
    World frame;
    BehaviorSystem behaviors;
    behaviors.init(frame);
    addBehavior<LastAsker>(frame.scene, frame.scene.createEntity());
    runningFrame(frame, behaviors);
    const uint64_t old = frame.scene.epoch();
    frame.sceneChange.load("scenes/next.json", old);
    runningFrame(frame, behaviors);
    CHECK(frame.scene.epoch() != old);
    CHECK(LastAsker::left == 1);
    CHECK(!frame.sceneChange.replacing());
    behaviors.shutdown(frame);
}

TEST("a restart of a world that a host opened is the handler's where there is one, and of one that a game's load brought the file's") {
    saveWorld(openProject(), "level.json", 1);
    World frame;
    int restarts = 0;
    frame.sceneChange.setRestartHandler([&] { ++restarts; });
    const auto restarted = [&] {
        const uint64_t old = frame.scene.epoch();
        frame.sceneChange.restart(old);
        frame.sceneChange.update(frame);
        return frame.scene.epoch() != old;
    };
    frame.sceneChange.open("scenes/level.json", frame.scene.epoch(), [](FrameContext&, SceneChange::OpenEnd) {});
    frame.sceneChange.update(frame);
    CHECK(!restarted());
    CHECK(restarts == 1);
    frame.sceneChange.load("scenes/level.json", frame.scene.epoch());
    frame.sceneChange.update(frame);
    CHECK(restarted());
    CHECK(restarts == 1);
}
