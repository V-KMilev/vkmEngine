// A world's arrival as SceneChange accounts for it, and the loading screen that draws it: the stage it says and its count, how its bar fills, when the world is covered and when the cover lifts.

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_serializer.h"
#include "preview/preview_framing.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"
#include "system/loading/loading_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"
#include "harness/scratch.h"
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
    frame.sceneChange.update(frame);
    return frame.sceneChange.arrival();
}

void saveWorld(const std::filesystem::path& root, const std::string& name) {
    Scene scene;
    scene.createEntity();
    REQUIRE(SceneSerializer::save(scene, ResourceManager{}, (root / Roots::Folder::scenes / name).string()));
}

} // namespace

TEST("a world's arrival counts what its stages have left under the words of their step, and neither the count, its step's share nor the bar goes back") {
    Standing frame;
    frame.sceneChange.coverUntilReady();
    CHECK(frame.sceneChange.covered());
    float bar   = 0.0f;
    float share = 0.0f;
    Stage step  = Stage::Expected;
    const auto at = [&](ArrivalStages::Stage stage, uint32_t left) -> const Arrival& {
        if (frame.sceneChange.arriving()->stage() >= ArrivalStages::Stage::Uploads) frame.bringTo(stage, left);
        const Arrival& arrival = updated(frame);
        CHECK(arrival.progress >= bar);
        CHECK(arrival.progress < 1.0f);
        CHECK(arrival.share >= (arrival.stage == step ? share : 0.0f));
        CHECK(arrival.share < 1.0f);
        bar   = arrival.progress;
        share = arrival.share;
        step  = arrival.stage;
        return arrival;
    };

    frame.readiness.programs = 4;
    CHECK(counts(at(ArrivalStages::Stage::Programs, 0), Stage::Programs, 0, 4));
    frame.readiness.compiled = 3;
    CHECK(counts(at(ArrivalStages::Stage::Programs, 0), Stage::Programs, 3, 4));
    frame.readiness = {};
    // A frame of its own, which is one to do, has passed.
    CHECK(at(ArrivalStages::Stage::Programs, 0).stage == Stage::Assets);

    // How far through a step of @p many parts, the first @p passed of them done and @p part of the next.
    const auto isThrough = [&](float passed, float part, float many) { return std::abs(share - (passed + part) / many) < 1e-5f; };
    const uint32_t before = frame.sceneChange.arrival().total;
    CHECK(counts(at(ArrivalStages::Stage::Uploads, 5), Stage::Assets, before, before + 5));
    CHECK(isThrough(3.0f, 0.0f, 4.0f));
    CHECK(counts(at(ArrivalStages::Stage::Uploads, 2), Stage::Assets, before + 3, before + 5));
    CHECK(isThrough(3.0f, 3.0f / 5.0f, 4.0f));
    const float uploading = bar;
    CHECK(counts(at(ArrivalStages::Stage::StandIns, 8), Stage::Lighting, 0, 8));
    CHECK(bar > uploading);
    // Its first part, the sky, is done, which had next to nothing to do.
    CHECK(isThrough(1.0f, 0.0f, 6.0f));
    CHECK(counts(at(ArrivalStages::Stage::StandIns, 5), Stage::Lighting, 3, 8));
    // Far more than all before it, which is no less of the step for that.
    CHECK(counts(at(ArrivalStages::Stage::Captures, 30), Stage::Lighting, 3, 33));
    CHECK(bar == static_cast<float>(ArrivalStages::Stage::Captures) / static_cast<float>(ArrivalStages::Stage::Over));
    CHECK(isThrough(5.0f, 0.0f, 6.0f));
    CHECK(counts(at(ArrivalStages::Stage::Captures, 20), Stage::Lighting, 13, 33));
    CHECK(isThrough(5.0f, 10.0f / 30.0f, 6.0f));
    // More of it than was seen: the bar stands until what is done passes it.
    CHECK(counts(at(ArrivalStages::Stage::Captures, 40), Stage::Lighting, 13, 53));
    CHECK(isThrough(5.0f, 10.0f / 30.0f, 6.0f));
    CHECK(counts(at(ArrivalStages::Stage::Captures, 20), Stage::Lighting, 33, 53));
    CHECK(isThrough(5.0f, 30.0f / 50.0f, 6.0f));
    CHECK(frame.sceneChange.covered());

    frame.sceneChange.arriving()->finish();
    CHECK(updated(frame).stage == Stage::Ready);
    CHECK(frame.sceneChange.arrival().progress == 1.0f);
    CHECK(!frame.sceneChange.covered());
}

TEST("a scene's own picture shows while it loads, however its path is spelled, the game's while another does, and one that cannot be read is said once and the engine's screen shows in its place") {
    const std::filesystem::path root = openCookingProject();
    for (const char* picture : {"loading/square.png", "loading/harbor.png"}) {
        writeImage(root / picture, 4, 4, 4, std::vector<uint8_t>(64, 200));
    }
    Standing frame;
    frame.project.loading.picture = "loading/square.png";
    frame.project.loading.scenes  = {
        {"scenes/harbor.json", "loading/harbor.png"},
        {"scenes/cellar.json", "loading/cellar.png"},
    };
    LoadingSystem loading;
    const auto shownFor = [&](const std::string& scene) {
        frame.sceneChange.load(scene, frame.scene.epoch());
        loading.update(frame);
        const LoadingBackdrop& shown = frame.loading->backdrop;
        return shown.fills ? shown.picture.name : std::string();
    };

    CHECK(shownFor("scenes/harbor.json") == "loading/harbor.png");
    CHECK(shownFor("./scenes/../scenes/harbor.json") == "loading/harbor.png");
    CHECK(shownFor("scenes/square.json") == "loading/square.png");
    CHECK(shownFor("scenes/cellar.json").empty());
    CHECK(shownFor("scenes/cellar.json").empty());
    CHECK(countInLog("Loading picture 'loading/cellar.png' is not in its asset table") == 1);
    CHECK(frame.loading->backdrop.picture.name == EngineImages::LOGO.name);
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
        beginWork(frame);
        frame.sceneChange.update(frame);
        CHECK(frame.scene.epoch() == old);
    }
    const auto replaced = [&] {
        beginWork(frame);
        frame.sceneChange.update(frame);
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

    loading.update(frame);
    const LoadingFrame& shown = *frame.loading;
    CHECK(shown.opacity == 1.0f);
    CHECK(counts(shown, Stage::Lighting, 0, 8));

    frame.sceneChange.arriving()->finish();
    updated(frame);
    REQUIRE(!frame.sceneChange.arrival().waiting());
    loading.update(frame);
    CHECK(frame.loading->stage == Stage::Ready);
    CHECK(frame.loading->isShowing());  // fading, not cut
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
    loader.update(frame);
    REQUIRE(load.finish(frame.scene));

    const auto landed = [&] {
        loader.update(frame);
        const TextureHandle dot = frame.resources.findTexture("assets/dot.png", {});
        return dot && !frame.resources.get(dot).loading;
    };
    WAIT_FOR(landed());
}
