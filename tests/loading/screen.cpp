// A world's arrival as SceneChange accounts for it, and the loading screen that draws it: the stage it says and its count, how its bar fills, when the world is covered and when the cover lifts.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "core/host_chrome.h"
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
#include "ui/style/editor_style.h"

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

constexpr Stage STEPS[] = {Stage::Programs, Stage::Assets, Stage::Lighting};  ///< The steps the loading screen shows.

// A glyph for each character but a space.
size_t inkedIn(const std::string& text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) { return c != ' '; }));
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
    loading.update(frame);

    const uint64_t before = allocations();
    for (uint32_t done = 101; done < 200; ++done) {
        frame.bringTo(ArrivalStages::Stage::Captures, 1000 - done);
        updated(frame);
        loading.update(frame);
    }
    CHECK(allocations() - before == 0);
    REQUIRE(frame.cover != nullptr);
    CHECK(glyphsIn(*frame.cover) > 0);
}

TEST("the engine's loading screen lays out its mark in its glow, the game's name, the scene's and three steps, the one at work with its share") {
    const std::filesystem::path root = openProject();
    Standing frame;
    addEngineFont(frame.resources);
    frame.project.name = "Town";
    LoadingSystem loading;
    frame.sceneChange.load("scenes/harbor.json", frame.scene.epoch());
    loading.update(frame);

    REQUIRE(frame.cover != nullptr);
    const LoadingFrame& shown = *frame.loading;
    CHECK(shown.backdrop.picture.name == EngineImages::LOGO.name);
    CHECK(!shown.backdrop.fills);
    CHECK(shown.backdrop.glow.w > 0.0f);
    CHECK(shown.backdrop.pictureBox.max().y < 540.0f);
    // Asked for, it is at the start of its assets' step.
    std::string words = "Town harbor";
    for (const Stage step : STEPS) words += stageWords(step);
    CHECK(glyphsIn(*frame.cover) == inkedIn(words + "0%"));
    for (const UIQuad& quad : frame.cover->quads) CHECK(quad.rect.y >= shown.backdrop.pictureBox.max().y);

    // A world built in code has no scene's name, and five of the six parts of its light are done.
    Standing counted;
    addEngineFont(counted.resources);
    counted.project.name = "Town";
    counted.sceneChange.coverUntilReady();
    for (int i = 0; i < 2; ++i) updated(counted);
    counted.bringTo(ArrivalStages::Stage::Captures, 30);
    updated(counted);
    loading.update(counted);
    words = "Town";
    for (const Stage step : STEPS) words += stageWords(step);
    CHECK(glyphsIn(*counted.cover) == inkedIn(words + "83%"));
}

TEST("a world asked for while the startup programs compile is at their step, and at its assets' once they are done, so no step is done and then at work again") {
    Standing frame;
    addEngineFont(frame.resources);
    LoadingSystem loading;
    frame.sceneChange.load("scenes/harbor.json", frame.scene.epoch());
    // The bars filled: a step at work that counts nothing yet has none, one that is done a whole one.
    const auto filled = [&] {
        loading.update(frame);
        const auto accent = [](const UIQuad& quad) {
            return glm::vec3(quad.top) == glm::vec3(EditorStyle::ACCENT.x, EditorStyle::ACCENT.y, EditorStyle::ACCENT.z);
        };
        return std::count_if(frame.cover->quads.begin(), frame.cover->quads.end(), accent);
    };
    REQUIRE(frame.sceneChange.arrival().stage == Stage::Expected);
    frame.readiness.programs = 4;
    CHECK(filled() == 0);
    frame.readiness.compiled = 4;
    CHECK(filled() == 1);
}

TEST("the engine's loading screen is drawn in the editor's colors, over the shade of the editor's previews") {
    Standing frame;
    addEngineFont(frame.resources);
    frame.project.name = "Town";
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    for (int i = 0; i < 2; ++i) updated(frame);
    frame.bringTo(ArrivalStages::Stage::Captures, 30);
    updated(frame);
    loading.update(frame);

    const auto editors = [](const glm::vec4& color) {
        const ImVec4 palette[] = {
            EditorStyle::TEXT,
            EditorStyle::TEXT_LABEL,
            EditorStyle::TEXT_SECONDARY,
            EditorStyle::RAISED,
            EditorStyle::ACCENT,
        };
        const auto same = [&](const ImVec4& c) { return glm::vec3(color) == glm::vec3(c.x, c.y, c.z); };
        return std::any_of(std::begin(palette), std::end(palette), same);
    };
    const LoadingBackdrop& backdrop = frame.loading->backdrop;
    CHECK(glm::vec3(backdrop.shade) == displayRGB(PREVIEW_SHADE));
    CHECK(editors(backdrop.glow));
    REQUIRE(frame.cover != nullptr);
    REQUIRE(!frame.cover->quads.empty());
    for (const UIQuad& quad : frame.cover->quads) CHECK(editors(quad.top));
}

TEST("the engine's loading screen in a view too short for it is drawn smaller, all of it inside the view") {
    Standing frame;
    addEngineFont(frame.resources);
    frame.project.name    = "Town";
    frame.chrome.viewport = {0, 0, 1200, 195};
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    updated(frame);
    loading.update(frame);

    REQUIRE(frame.cover != nullptr);
    const LoadingBackdrop& backdrop = frame.loading->backdrop;
    CHECK(backdrop.pictureBox.pos.y >= 0.0f);
    CHECK(backdrop.pictureBox.max().y <= 195.0f);
    for (const UIQuad& quad : frame.cover->quads) {
        CHECK(quad.rect.y >= 0.0f);
        CHECK(quad.rect.w <= 195.0f);
    }
}

TEST("a game's picture fills its loading screen, the steps at its foot over a shade, with neither mark nor names") {
    const std::filesystem::path root = openCookingProject();
    writeImage(root / "loading/square.png", 4, 4, 4, std::vector<uint8_t>(64, 200));
    Standing frame;
    addEngineFont(frame.resources);
    frame.project.name            = "Town";
    frame.project.loading.picture = "loading/square.png";
    LoadingSystem loading;
    frame.sceneChange.coverUntilReady();
    for (int i = 0; i < 2; ++i) updated(frame);
    frame.bringTo(ArrivalStages::Stage::Captures, 30);
    updated(frame);
    loading.update(frame);

    REQUIRE(frame.cover != nullptr);
    const LoadingFrame& shown = *frame.loading;
    CHECK(shown.backdrop.picture.name == "loading/square.png");
    CHECK(shown.backdrop.picture.folder == &AssetFolder::project());
    CHECK(shown.backdrop.fills);
    CHECK(shown.backdrop.glow.w == 0.0f);
    std::string words;
    for (const Stage step : STEPS) words += stageWords(step);
    CHECK(glyphsIn(*frame.cover) == inkedIn(words + "83%"));
    for (const UIQuad& quad : frame.cover->quads) CHECK(quad.rect.y > 1080.0f * 0.75f);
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

TEST("a loading screen's content comes in once its picture is up and stays in while the same one shows, from nothing again for another or one written again, and does not start to come in as the screen fades out") {
    const std::filesystem::path root = openCookingProject();
    const std::filesystem::path file = root / "loading/square.png";
    writeImage(file, 4, 4, 4, std::vector<uint8_t>(64, 200));
    Standing frame;
    LoadingSystem loading;
    loading.init(frame);
    const auto play = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            frame.clock.requestStep();
            frame.clock.beginFrame();
            while (frame.clock.consumeFixedStep()) {}
            updated(frame);
            loading.update(frame);
        }
        return frame.loading->content;
    };
    // Frames of a step each, and two more.
    const auto seconds = [&](float s) {
        return static_cast<int>(std::ceil(s / frame.clock.fixedStep())) + 2;
    };
    const auto lift = [&] {
        frame.sceneChange.arriving()->finish();
        play(1);
        REQUIRE(frame.loading->isShowing());
        const float content = frame.loading->content;
        play(seconds(LoadingSystem::FADE_SECONDS) / 2);
        REQUIRE(frame.loading->isShowing());
        CHECK(frame.loading->content == content);
        play(seconds(LoadingSystem::FADE_SECONDS));
        REQUIRE(!frame.loading->isShowing());
        return content;
    };

    frame.sceneChange.coverUntilReady();
    frame.readiness.loadingPending = true;
    CHECK(play(seconds(2.0f * LoadingSystem::CONTENT_SECONDS)) == 0.0f);
    // Up in the frame that the screen begins to fade out in: the shade alone was seen.
    frame.readiness.loadingPending = false;
    CHECK(lift() == 0.0f);

    // Up behind the world, so a cover with the same picture opens on it.
    CHECK(play(seconds(LoadingSystem::CONTENT_SECONDS)) == 1.0f);
    frame.sceneChange.coverUntilReady();
    CHECK(play(1) == 1.0f);
    lift();

    frame.project.loading.picture = "loading/square.png";
    frame.sceneChange.coverUntilReady();
    CHECK(play(1) == 0.0f);
    CHECK(frame.loading->backdrop.picture.name == "loading/square.png");
    CHECK(play(seconds(LoadingSystem::CONTENT_SECONDS)) == 1.0f);
    lift();

    std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::seconds(2));
    frame.sceneChange.coverUntilReady();
    CHECK(play(1) == 0.0f);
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

        const uint64_t world = frame.scene.epoch();
        const int failed     = countInLog("failed to load; staying in the current one");
        frame.sceneChange.load("scenes/none.json", world);
        CHECK(frame.sceneChange.replacing());
        CHECK(frame.sceneChange.arriving() == nullptr);
        CHECK(frame.sceneChange.arrival().stage == Stage::Expected);
        const auto loadFailed = [&] {
            beginWork(frame);
            frame.sceneChange.update(frame);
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
    frame.sceneChange.update(frame);
    CHECK(quits == 1);
    CHECK(!frame.sceneChange.replacing());
    for (int i = 0; i < 100; ++i) {
        frame.sceneChange.update(frame);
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
