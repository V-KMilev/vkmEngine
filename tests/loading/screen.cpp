// A world's arrival as SceneChange accounts for it, and the loading screen that draws it: the stage it says and its count, how its bar fills, when the world is covered and when the cover lifts.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <thread>
#include <vector>

#include "core/clock.h"
#include "core/frame/arrival_stages.h"
#include "core/frame/loading_bar.h"
#include "core/frame/loading_frame.h"
#include "core/frame/scene_change.h"
#include "core/frame_work.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/scene.h"
#include "io/asset/asset_loader.h"
#include "io/project/roots.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"
#include "system/loading/loading_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/screen.h"
#include "harness/workers.h"
#include "harness/world.h"
#include "loading/drawn_world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using Stage = Arrival::Stage;

// A drawn world whose time stands, so no tick of it is waited for.
struct Standing : DrawnWorld {
    Standing() { clock.setPaused(true); }
};

bool counts(const Arrival& arrival, Stage stage, uint32_t done, uint32_t total) {
    return arrival.stage == stage && arrival.done == done && arrival.total == total;
}

const Arrival& updated(World& frame) {
    frame.sceneChange.update(frame.ctx);
    return frame.sceneChange.arrival();
}

void saveWorld(const std::filesystem::path& root, const std::string& name) {
    Scene scene;
    scene.createEntity();
    REQUIRE(SceneSerializer::save(scene, ResourceManager{}, (root / Roots::Folder::scenes / name).string()));
}

} // namespace

TEST("a world's arrival counts what its stages have left under the words of their step, and neither the count within a step nor the bar goes back") {
    Standing frame;
    frame.sceneChange.coverUntilReady();
    CHECK(frame.sceneChange.covered());
    float bar = 0.0f;
    const auto at = [&](ArrivalStages::Stage stage, uint32_t left) -> const Arrival& {
        if (frame.sceneChange.arriving()->stage() >= ArrivalStages::Stage::Uploads) frame.bringTo(stage, left);
        const Arrival& arrival = updated(frame);
        CHECK(arrival.progress >= bar);
        CHECK(arrival.progress < 1.0f);
        bar = arrival.progress;
        return arrival;
    };

    frame.readiness.programs = 4;
    CHECK(counts(at(ArrivalStages::Stage::Programs, 0), Stage::Programs, 0, 4));
    frame.readiness.compiled = 3;
    CHECK(counts(at(ArrivalStages::Stage::Programs, 0), Stage::Programs, 3, 4));
    frame.readiness = {};
    // A frame of its own, which is one to do, has passed.
    CHECK(at(ArrivalStages::Stage::Programs, 0).stage == Stage::Assets);

    const uint32_t before = frame.sceneChange.arrival().total;
    CHECK(counts(at(ArrivalStages::Stage::Uploads, 5), Stage::Assets, before, before + 5));
    CHECK(counts(at(ArrivalStages::Stage::Uploads, 2), Stage::Assets, before + 3, before + 5));
    const float uploading = bar;
    CHECK(counts(at(ArrivalStages::Stage::StandIns, 8), Stage::Lighting, 0, 8));
    CHECK(bar > uploading);
    CHECK(counts(at(ArrivalStages::Stage::StandIns, 5), Stage::Lighting, 3, 8));
    // More than all before it, none of which is a share of this one.
    CHECK(counts(at(ArrivalStages::Stage::Captures, 30), Stage::Lighting, 3, 33));
    CHECK(bar == static_cast<float>(ArrivalStages::Stage::Captures) / static_cast<float>(ArrivalStages::Stage::Over));
    CHECK(counts(at(ArrivalStages::Stage::Captures, 20), Stage::Lighting, 13, 33));
    // More of it than was seen, which makes the share done of it smaller.
    CHECK(counts(at(ArrivalStages::Stage::Captures, 40), Stage::Lighting, 13, 53));
    CHECK(frame.sceneChange.covered());

    frame.sceneChange.arriving()->finish();
    CHECK(updated(frame).stage == Stage::Ready);
    CHECK(frame.sceneChange.arrival().progress == 1.0f);
    CHECK(!frame.sceneChange.covered());
}

TEST("the loading screen's one line says its stage and its count, in the words every host shows") {
    Arrival arrival{Stage::Assets, 0.5f, 1348, 2062};
    char line[64];
    statusLine(arrival, line, sizeof(line));
    CHECK(std::strcmp(line, "Loading assets 1348 / 2062") == 0);
    arrival = Arrival{Stage::Expected, 0.0f, 0, 0};
    statusLine(arrival, line, sizeof(line));
    CHECK(std::strcmp(line, "Loading the world") == 0);
    arrival.stage = Stage::Ready;
    statusLine(arrival, line, sizeof(line));
    CHECK(std::strcmp(line, "Ready") == 0);
    CHECK(std::strcmp(stageWords(Stage::Programs), "Compiling shaders") == 0);
}

TEST("a frame of a world's arrival and of the screen that draws it allocates nothing, its line's count changing every frame") {
    Standing frame;
    addEngineFont(frame.resources);
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    for (int i = 0; i < 2; ++i) updated(frame);
    frame.bringTo(ArrivalStages::Stage::Captures, 1000);
    updated(frame);
    // A line as long as those to come, which the screen has laid out once.
    frame.bringTo(ArrivalStages::Stage::Captures, 900);
    updated(frame);
    loading.update(frame.ctx);

    const uint64_t before = allocations();
    for (uint32_t done = 101; done < 200; ++done) {
        frame.bringTo(ArrivalStages::Stage::Captures, 1000 - done);
        updated(frame);
        loading.update(frame.ctx);
    }
    CHECK(allocations() - before == 0);
    REQUIRE(frame.ctx.cover != nullptr);
    CHECK(glyphsIn(*frame.ctx.cover) > 0);
}

TEST("the loading screen says the step under way in a list of its own, above its bar, and a host that draws the screen itself is laid out none of it") {
    Standing frame;
    addEngineFont(frame.resources);
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    updated(frame);
    loading.update(frame.ctx);

    REQUIRE(frame.ctx.cover != nullptr);
    char line[96];
    statusLine(*frame.ctx.loading, line, sizeof(line));
    const size_t inked = static_cast<size_t>(
        std::count_if(line, line + std::strlen(line), [](char c) { return c != ' '; })
    );
    CHECK(glyphsIn(*frame.ctx.cover) == inked);
    const LoadingBarRect bar = loadingBar(1920.0f, 1080.0f);
    for (const UIQuad& quad : frame.ctx.cover->quads) CHECK(quad.rect.w <= bar.y);

    Standing drawn;
    drawn.chrome.drawsCover = true;
    addEngineFont(drawn.resources);
    drawn.sceneChange.coverUntilReady();
    updated(drawn);
    loading.update(drawn.ctx);
    CHECK(drawn.ctx.loading->isShowing());
    CHECK(drawn.ctx.cover == nullptr);
}

TEST("a world asked for is covered from the ask, its load held until the screen has covered the frames shown, and until it is ready") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "next.json");
    Standing frame;
    const uint64_t old = frame.scene.epoch();

    frame.sceneChange.load("scenes/next.json", old);
    CHECK(frame.sceneChange.covered());
    CHECK(frame.sceneChange.arrival().stage == Stage::Expected);

    // The ask's frame and the next are the cover's: no load holds them, whatever the read.
    for (uint32_t i = 0; i < SceneChange::COVERED_FRAMES; ++i) {
        frame.sceneChange.update(frame.ctx);
        CHECK(frame.scene.epoch() == old);
    }
    const auto replaced = [&] {
        frame.work.beginFrame(std::chrono::steady_clock::now(), 0.0f, frame.sceneChange.covered());
        frame.sceneChange.update(frame.ctx);
        return frame.scene.epoch() != old;
    };
    WAIT_FOR(replaced());

    // In place, covered until the renderer has brought it up.
    CHECK(frame.sceneChange.covered());
    for (int i = 0; i < 10; ++i) CHECK(updated(frame).waiting());
    frame.sceneChange.arriving()->finish();
    CHECK(!updated(frame).waiting());
    CHECK(!frame.sceneChange.covered());
}

TEST("a load that fails leaves the arrival of the world that stands as it was: one coming up goes on from the stage it had come to, and one that was up is shown") {
    openProject();
    for (const bool up : {false, true}) {
        Standing frame;
        frame.sceneChange.coverUntilReady();
        // The frame it is put in place in, and one of its own.
        for (int i = 0; i < 2; ++i) updated(frame);
        frame.bringTo(ArrivalStages::Stage::Warming);
        if (up) frame.sceneChange.arriving()->finish();
        CHECK(updated(frame).waiting() == !up);
        const float progress = frame.sceneChange.arrival().progress;

        const uint64_t world  = frame.scene.epoch();
        const int      failed = countInLog("failed to load; staying in the current one");
        frame.sceneChange.load("scenes/none.json", world);
        CHECK(frame.sceneChange.replacing());
        CHECK(frame.sceneChange.arriving() == nullptr);
        CHECK(frame.sceneChange.arrival().stage == Stage::Expected);
        const auto loadFailed = [&] {
            frame.sceneChange.update(frame.ctx);
            return !frame.sceneChange.replacing();
        };
        WAIT_FOR(loadFailed());
        CHECK(frame.scene.epoch() == world);
        CHECK(countInLog("failed to load; staying in the current one") == failed + 1);

        CHECK(frame.sceneChange.covered() == !up);
        CHECK(frame.sceneChange.arrival().progress >= progress);
        REQUIRE((frame.sceneChange.arriving() != nullptr) == !up);
        if (up) continue;
        CHECK(frame.sceneChange.arriving()->stage() == ArrivalStages::Stage::Warming);
        CHECK(updated(frame).waiting());
        frame.sceneChange.arriving()->finish();
        CHECK(!updated(frame).waiting());
        CHECK(!frame.sceneChange.covered());
    }
}

TEST("a quit takes with it what was asked in its frame, so nothing is on its way in as the host ends the session") {
    const std::filesystem::path root = openProject();
    saveWorld(root, "next.json");
    Standing frame;
    const uint64_t old = frame.scene.epoch();
    int quits = 0;
    frame.sceneChange.setQuitHandler([&] { ++quits; });
    std::vector<SceneChange::OpenEnd> heard;
    frame.sceneChange.open("scenes/next.json", old, [&](FrameContext&, SceneChange::OpenEnd end) { heard.push_back(end); });
    frame.sceneChange.quit();
    frame.sceneChange.update(frame.ctx);
    CHECK(quits == 1);
    CHECK(!frame.sceneChange.replacing());
    for (int i = 0; i < 100; ++i) {
        frame.sceneChange.update(frame.ctx);
        CHECK(!frame.sceneChange.covered());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(frame.scene.epoch() == old);
    CHECK(heard == std::vector<SceneChange::OpenEnd>{SceneChange::OpenEnd::GivenUp});
}

TEST("the splash covers the world while it shows, and a world arriving where no screen draws is covered until it is ready") {
    World frame;
    frame.sceneChange.setSplashShows(true);
    CHECK(frame.sceneChange.covered());
    frame.sceneChange.setSplashShows(false);
    CHECK(!frame.sceneChange.covered());

    // A server's: its world arrives all the same and is seen once it has run a tick. Nobody waits for a renderer.
    frame.sceneChange.coverUntilReady();
    CHECK(updated(frame).waiting());
    CHECK(frame.sceneChange.covered());
    frame.clock.requestStep();
    frame.clock.beginFrame();
    while (frame.clock.consumeFixedStep()) {}
    CHECK(!updated(frame).waiting());
    CHECK(!frame.sceneChange.covered());
}

TEST("the loading screen cuts in over a world on its way in, says what the arrival says, and fades once it is ready") {
    Standing frame;
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    // The frame it is put in place in, and one of its own.
    for (int i = 0; i < 2; ++i) updated(frame);
    frame.bringTo(ArrivalStages::Stage::Sky, 8);
    updated(frame);

    loading.update(frame.ctx);
    const LoadingFrame& shown = *frame.ctx.loading;
    CHECK(shown.opacity == 1.0f);
    CHECK(counts(shown, Stage::Lighting, 0, 8));

    frame.sceneChange.arriving()->finish();
    updated(frame);
    REQUIRE(!frame.sceneChange.arrival().waiting());
    loading.update(frame.ctx);
    CHECK(frame.ctx.loading->stage == Stage::Ready);
    CHECK(frame.ctx.loading->isShowing());  // fading, not cut
}

TEST("a texture a component names lands, read on the pool as the build asks for it, before its world is swapped in or after") {
    const std::filesystem::path root = openCookingProject();
    std::vector<uint8_t> texels(8 * 8 * 4, 200);
    writeImage(root / "assets/dot.png", 8, 8, 4, texels);
    {
        ResourceManager authored;
        Scene           scene;
        UIImage         image;
        image.texture = loadTexture("assets/dot.png", {}, authored);
        scene.add(scene.createEntity(), image);
        REQUIRE(SceneSerializer::save(scene, authored, (root / Roots::Folder::scenes / "dot.json").string()));
    }

    // Built on the frame while the workers wait, then the frames before its swap land what the workers read.
    World             frame;
    AsyncLoaderSystem loader;
    SceneLoad         load("scenes/dot.json", frame.resources);
    {
        HeldWorkers held;
        do {
            load.step();
        } while (!load.built());
        held.release();
    }
    loader.update(frame.ctx);
    REQUIRE(load.finish(frame.scene));

    const auto landed = [&] {
        loader.update(frame.ctx);
        const TextureHandle dot = frame.resources.findTexture("assets/dot.png", {});
        return dot && !frame.resources.get(dot).loading;
    };
    WAIT_FOR(landed());
}
