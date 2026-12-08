// How a world is readied behind the loading screen, stage by stage, until the screen lifts over a picture that holds still.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame_work.h"
#include "frame/gl_warming.h"
#include "io/project/render_settings.h"
#include "offline/gl_capture_settle.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_sky.h"
#include "resource/asset/texture_asset.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using Stage = ArrivalStages::Stage;

void addGrid(Scene& scene, const glm::vec3& center, const glm::vec3& half, uint32_t a) {
    const EntityId id = scene.createEntity();
    Transform at;
    at.position = center;
    scene.add(id, at);
    IrradianceVolume grid;
    grid.halfExtents = half;
    grid.resolutionX = grid.resolutionY = grid.resolutionZ = a;
    scene.add(id, grid);
}

void addProbe(Scene& scene, const glm::vec3& center) {
    const EntityId id = scene.createEntity();
    Transform at;
    at.position = center;
    scene.add(id, at);
    ReflectionProbe probe;
    probe.halfExtents = {3.0f, 3.0f, 3.0f};
    scene.add(id, probe);
}

void addFixed(Scene& scene, ResourceManager& r) {
    const MeshHandle block    = r.add(engineShape(EngineShapes::CUBE), "test:block");
    const MaterialHandle look = material(r, "test:slab", glm::vec3(0.7f));
    scene.get<Mesh>(place(scene, block, look, {0.0f, 0.1f, 0.0f}, {4.0f, 0.2f, 4.0f})).movable = false;
    scene.get<Mesh>(place(scene, block, look, {0.0f, 0.7f, 0.0f})).movable = false;
}

} // namespace

TEST("a world arriving under another sky is drawn whole once that sky is baked, and shows no sooner than both") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // Slow, so the sky's bake is the last thing the world owes: a yard has nothing new to send up and is drawn whole sooner.
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto world = [&](float elevation) {
        yard(screen.scene(), screen.resources());
        screen.scene().environment().sky.sunElevation = elevation;
    };

    bool baking     = false;  // Whether the sky's bake was under way before the world was drawn whole.
    bool bakedFirst = false;  // Whether it had landed by the frame the world was.
    bool drawn      = false;
    bool drawnFirst = false;
    bool lifted     = false;

    uint32_t sinceDrawn = 0;  // The most steps owed from the frame it was drawn whole.
    int shown = 0;
    arrival.play([&] { world(60.0f); }, [&] { world(20.0f); }, [&](int) {
        if (!drawn) {
            drawn = reached(screen, Stage::Captures);
            if (drawn) bakedFirst = !screen.gl().sky().baking();
            else       baking     = baking || screen.gl().sky().baking();
        }
        if (drawn) sinceDrawn = std::max(sinceDrawn, arrival.owed());
        if (!lifted && !arrival.covered()) {
            lifted     = true;
            drawnFirst = drawn;
        }
        // A sky baked after it lifted would be begun by then.
        return lifted && ++shown > 2;
    });

    const char* sky = baking ? "baking" : "not baking";
    std::printf("  its sky %s before it was drawn whole, %u steps owed from then on\n", sky, sinceDrawn);
    REQUIRE(lifted);
    CHECK(drawnFirst);
    CHECK(baking);
    CHECK(bakedFirst);
    // None: its own sky had landed, and a yard has no captures.
    CHECK(sinceDrawn == 0u);
}

TEST("what the frame's jobs learned outlives the world they learned it in: the next world behind the loading screen has its first slice warmed at the cost the last one's taught, where that one's first was of a cost not known yet") {
    Arriving arrival;
    Screen& screen  = arrival.screen;
    FrameWork& work = screen.game().engine().work();
    // The GPU time charged to each covered world's first warmed slice; 0 while a slice's cost is not known.
    std::vector<double> firstSlice;
    bool warmed = false;  // Whether the world under the screen had a slice warmed.
    const auto next = [&] { yard(screen.scene(), screen.resources()); };
    arrival.play(next, next, [&](int) {
        for (const FrameWork::Report& report : work.report()) {
            if (warmed || std::strcmp(report.name, "Render/Warming") != 0 || report.worst.units == 0) continue;
            warmed = true;
            firstSlice.push_back(report.worst.gpuCharged);
        }
        work.forgetWorst();
        if (arrival.covered() || !warmed) return false;
        if (firstSlice.size() == 2) return true;
        warmed = false;
        arrival.start(next);
        return false;
    });

    REQUIRE(firstSlice.size() == 2u);
    CHECK(firstSlice[0] == 0.0);
    CHECK(firstSlice[1] > 0.0);
}

TEST("a world is drawn whole behind the loading screen no sooner than the maps it came with are up, and a texture the game writes every frame and one it adds every frame hold it none") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    ResourceManager& r = screen.resources();
    constexpr uint32_t MAPS = 8;
    constexpr uint32_t SIDE = 256;
    // Slow until the maps are up, so with a map added every frame the queue is never empty.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };

    std::vector<TextureHandle> maps;
    TextureHandle written;
    const auto left = [&] {
        return std::count_if(maps.begin(), maps.end(), [&](TextureHandle map) { return !screen.gl().isUploaded(map, r.get(map).version()); });
    };
    int waited = 0;  // Frames the maps were waited for.
    int lifted = 0;
    uint32_t queued = 0;           // Assets still to go up once the maps were.
    uint32_t owed   = UINT32_MAX;  // The uploads the screen waits for, as the last frame left them.
    bool rose = false;  // Whether what came since was counted among them.
    arrival.play([&] { yard(screen.scene(), r); }, [&] {
        yard(screen.scene(), r);
        for (uint32_t i = 0; i < MAPS; ++i) maps.push_back(texture(r, "test:map" + std::to_string(i), SIDE, TextureUsage::Color, white));
        written = texture(r, "test:written", 64, TextureUsage::Color, white);
    }, [&](int after) {
        const ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
        if (arriving && arriving->stage() == Stage::Uploads && arriving->left() > 0) {
            rose = rose || arriving->left() > owed;
            owed = arriving->left();
        }
        if (!reached(screen, Stage::Sky)) {
            ++waited;
        } else if (queued == 0) {
            REQUIRE(left() == 0);
            queued = screen.readiness().uploads;
            REQUIRE(queued > 0);
            slow.setSlow(false);
        }
        r.edit(written);
        r.commit(written);
        texture(r, "test:added" + std::to_string(after), SIDE, TextureUsage::Color, white);
        if (!arrival.covered()) lifted = after;
        return lifted > 0;
    });

    std::printf("  the maps waited for over %d frames, %u assets queued then, lifted in frame %d\n", waited, queued, lifted);
    CHECK(waited > 1);
    CHECK(owed <= MAPS);
    CHECK(!rose);
    REQUIRE(lifted > 0);
}

TEST("behind the loading screen a sky whose frames' work is spent before the renderer runs takes a step of its bake each few frames, and one of another air asked for in play is baked there") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto world = [&](float elevation) {
        yard(screen.scene(), screen.resources());
        screen.scene().environment().sky.sunElevation = elevation;
    };

    // Behind the screen: the frames with a step, the most steps in one, and the longest run with none. Then in play, whether a bake of another air begins and lands.
    int stepped = 0;
    uint32_t most    = 0;
    uint32_t since   = 0;
    uint32_t longest = 0;
    uint32_t last    = 0;  // Steps of the bake under way at the last frame's end; 0 with none.
    int lifted = 0;
    bool asked  = false;
    bool landed = false;
    arrival.play([&] { world(60.0f); }, [&] { world(20.0f); }, [&](int after) {
        const GLSky& sky   = screen.gl().sky();
        const uint32_t now = sky.baking() ? sky.progress().done : 0;
        if (lifted == 0 && sky.baking()) {
            // A bake begun this frame counts from none.
            const uint32_t took = now >= last ? now - last : now;
            most    = std::max(most, took);
            since   = took > 0 ? 0 : since + 1;
            longest = std::max(longest, since);
            stepped += took > 0 ? 1 : 0;
        }
        last = now;
        if (lifted > 0) {
            asked  = asked || sky.baking();
            landed = asked && !sky.baking();
        }
        if (lifted == 0 && !arrival.covered()) {
            lifted = after;
            screen.scene().environment().sky.mie *= 2.0f;
        }
        return landed;
    });

    std::printf("  %d frames stepped behind the screen, %u steps in one at the most, %u in a row with none\n", stepped, most, longest);
    REQUIRE(stepped > 8);
    REQUIRE(lifted > 0);
    // A smallest piece of each job with work each FrameWork::PROGRESS_FRAMES + 1 frames, and no more.
    CHECK(most == 1u);
    CHECK(longest <= FrameWork::PROGRESS_FRAMES);
    REQUIRE(asked);
    CHECK(landed);
}

namespace {

enum class Change { BeforeItArrives, LampBehind, SunBehind, SunOverKept };

// A test for each change: all four in one outlast a test's time limit where frames are slow.
void holdsStill(Change change) {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // Slow, so a sky, a relight and a capture each span frames; at speed for the lightmaps once the bakes are begun.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const bool arrivesNew = change == Change::LampBehind || change == Change::SunBehind;
    EntityId lamp;
    Room room;
    const auto world = [&](const glm::vec3& color, bool another) {
        room = plainRoom(screen);
        // By the wall behind the eye, so the chrome ball shows it only as the probe captured it.
        lamp = addLamp(scene, {2.6f, 1.6f, 3.9f}, color, 30.0f, 6.0f);
        if (!another) return;
        const Shapes shapes(screen.resources());
        const MaterialHandle look = material(screen.resources(), "test:new", glm::vec3(0.7f));
        const EntityId block = place(scene, shapes.cube, look, {2.0f, 0.4f, -2.5f});
        scene.get<Mesh>(block).movable = false;
    };
    const glm::vec3 warm(1.0f, 0.2f, 0.05f);
    const glm::vec3 cool(0.05f, 0.2f, 1.0f);

    // First once the screen has faded, then once a capture's rest has passed and the renderer owes nothing.
    int began  = 0;
    int lifted = 0;
    double since = 0.0;  // Seconds played since the lift.
    bool overAgain = change != Change::BeforeItArrives;
    Picture first, later;
    const auto each = [&](int after) {
        const bool sun = change == Change::SunBehind || change == Change::SunOverKept;
        if (after == 1 && change == Change::LampBehind) scene.get<Light>(lamp).color = cool;
        if (after == 1 && sun)                          scene.environment().sky.sunElevation = 15.0f;
        if (began == 0 && reached(screen, Stage::Captures)) began = after;
        if (began > 0 && after == began + 4) slow.setSlow(false);
        if (lifted == 0 && !arrival.covered()) lifted = after;
        if (lifted > 0 && !overAgain) {
            overAgain = true;
            lifted    = 0;
            arrival.startOver([] {});
            return false;
        }
        if (lifted == 0 || after == lifted) return false;
        since += screen.game().clock().deltaTime();
        if (first.rgb.empty()) {
            if (since >= LoadingSystem::FADE_SECONDS) first = screen.picture();
            return false;
        }
        if (since < CAPTURE_REST || !screen.readiness().ready()) return false;
        later = screen.picture();
        return true;
    };
    if (arrivesNew) {
        arrival.play([&] { world(warm, false); }, [&] { world(warm, true); }, each);
    } else {
        arrival.playOver([&] { world(warm, false); }, [&] {
            if (change == Change::BeforeItArrives) scene.get<Light>(lamp).color = cool;
        }, each);
        REQUIRE(countInLog("Scene replaced by the same fixed world") > 0);
    }

    REQUIRE(lifted > 0);
    REQUIRE(!later.rgb.empty());
    const Rect ball = Rect::around(pixelOf(scene, room.eye, {1.0f, 0.6f, -1.0f}), 10);
    std::printf(
        "  lifted %d frames on: %.4f of the frame moves after, %.3f levels on average, %.3f on the ball\n",
        lifted,
        differing(first, later),
        meanApart(first, later),
        meanApart(first, later, ball)
    );
    CHECK(differing(first, later) < 0.002f);
    CHECK(meanApart(first, later) < 0.2f);
    CHECK(meanApart(first, later, ball) < 0.5f);
}

} // namespace

TEST_WITH_INFO_LOG("a baked room started over with its lamp changed since its kept captures were taken holds still from the moment the loading screen lifts") {
    holdsStill(Change::BeforeItArrives);
}

TEST_WITH_INFO_LOG("a baked room whose lamp changes while the loading screen hides it holds still from the moment the screen lifts") {
    holdsStill(Change::LampBehind);
}

TEST_WITH_INFO_LOG("a baked room whose sun moves while the loading screen hides it holds still from the moment the screen lifts") {
    holdsStill(Change::SunBehind);
}

TEST_WITH_INFO_LOG("a baked room started over as its sun moves holds still from the moment the loading screen lifts, though its sky bakes longer than its kept volume and probe") {
    holdsStill(Change::SunOverKept);
}

TEST("a light that never holds still holds no loading screen, with a volume that takes it and one whose every probe is refused, and in play it owes none, nor one that held still till then") {
    enum class Case { Moves, Refused, StillBehind };
    for (const Case at : {Case::Moves, Case::Refused, Case::StillBehind}) {
        const bool refused = at == Case::Refused;
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene   = screen.scene();
        // Slow, so a relight is under way at every frame's end; at speed for the rock's lightmaps once the world is drawn whole.
        SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        EntityId lamp;
        const auto world = [&](bool other) {
            yard(scene, screen.resources());
            const glm::vec3 center(0.0f, refused ? -20.0f : 1.5f, 0.0f);
            lamp = addLamp(scene, center + glm::vec3(0.0f, 1.0f, 2.0f), glm::vec3(1.0f), 10.0f, 8.0f);
            if (!other) return;
            addGrid(scene, center, {2.0f, 1.0f, 2.0f}, 2);
            addProbe(scene, center);
            if (!refused) return;
            const Shapes shapes(screen.resources());
            const MaterialHandle look = material(screen.resources(), "test:rock", glm::vec3(0.5f));
            const EntityId rock = place(scene, shapes.cube, look, center, glm::vec3(10.0f));
            scene.get<Mesh>(rock).movable = false;
        };

        constexpr int PLAYED = 60;
        int lifted = 0;
        int owing  = 0;
        arrival.play([&] { world(false); }, [&] { world(true); }, [&](int after) {
            Light& light = scene.get<Light>(lamp);
            if (refused && reached(screen, Stage::Captures)) slow.setSlow(false);
            if (lifted == 0 && !arrival.covered()) lifted = after;
            if (at != Case::StillBehind || lifted > 0) light.intensity = after % 2 == 0 ? 10.0f : 20.0f;
            if (lifted > 0 && !screen.readiness().ready()) ++owing;
            return lifted > 0 && after >= lifted + PLAYED;
        }, 1);

        std::printf("  lifted %d frames on\n", lifted);
        REQUIRE(lifted > 0);
        CHECK(owing == 0);
    }
}

namespace {

enum class Changed { Lamp, Sun, Probe, Volume, Block };

// A test for each change: all five in one outlast a test's time limit where frames are slow.
void changesForEver(Changed what) {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // Slow, so the bake a change asks for outlasts its rest.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    EntityId lamp;
    EntityId block;
    const auto change = [&](int times) {
        const float by = times % 2 == 0 ? 0.0f : 1.0f;
        switch (what) {
            case Changed::Lamp:
                scene.get<Light>(lamp).intensity = 10.0f + 10.0f * by;
                break;
            case Changed::Sun:
                scene.environment().sky.sunElevation = 20.0f + 20.0f * by;
                break;
            case Changed::Probe:
                scene.forEach<ReflectionProbe, Transform>([&](EntityId, ReflectionProbe&, Transform& at) { at.position.x = 0.5f * by; });
                break;
            case Changed::Volume:
                scene.forEach<IrradianceVolume, Transform>([&](EntityId, IrradianceVolume&, Transform& at) { at.position.x = 0.5f * by; });
                break;
            case Changed::Block:
                scene.get<Transform>(block).position.x = 0.5f * by;
                break;
        }
    };

    constexpr int EVERY = 12;    // Frames from a change to the next.
    constexpr int CAP   = 2000;  // The most frames each world is given.
    int changes = 0;
    int lifted  = 0;
    int rested  = 0;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        yard(scene, screen.resources());
        lamp = addLamp(scene, {0.0f, 2.5f, 2.0f}, glm::vec3(1.0f), 10.0f, 8.0f);
        addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
        addProbe(scene, {0.0f, 1.5f, 0.0f});
        const Shapes shapes(screen.resources());
        block = place(scene, shapes.cube, material(screen.resources(), "test:block", glm::vec3(0.7f)), {0.0f, 0.5f, 0.0f}, glm::vec3(0.3f));
        // Fixed only when it is what changes, as its lightmap bakes in many pieces.
        scene.get<Mesh>(block).movable = what != Changed::Block;
    }, [&](int after) {
        if (lifted == 0 && !arrival.covered()) {
            lifted = after;
            slow.setSlow(false);
        }
        if (lifted == 0 && after % EVERY == 0) change(++changes);
        if (lifted > 0 && screen.gl().bakesRest()) rested = after;
        return after >= CAP || rested > 0;
    }, 1);

    std::printf("  lifted %d frames on, after %d changes; its bakes rested %d on\n", lifted, changes, rested - lifted);
    REQUIRE(lifted > 0);
    CHECK(changes > 1);
    CHECK(rested > 0);
}

} // namespace

TEST_WITH_INFO_LOG("a lamp that rests and changes again for ever holds no loading screen, though its bake outlasts each rest, and once it rests in play the bakes follow it") {
    changesForEver(Changed::Lamp);
}

TEST_WITH_INFO_LOG("a sun that rests and moves again for ever holds no loading screen, though its bake outlasts each rest, and once it rests in play the bakes follow it") {
    changesForEver(Changed::Sun);
}

TEST_WITH_INFO_LOG("a probe that rests and moves again for ever holds no loading screen, though its bake outlasts each rest, and once it rests in play the bakes follow it") {
    changesForEver(Changed::Probe);
}

TEST_WITH_INFO_LOG("a volume that rests and moves again for ever holds no loading screen, though its bake outlasts each rest, and once it rests in play the bakes follow it") {
    changesForEver(Changed::Volume);
}

TEST_WITH_INFO_LOG("a fixed block that rests and moves again for ever holds no loading screen, though its bake outlasts each rest, and once it rests in play the bakes follow it") {
    changesForEver(Changed::Block);
}

TEST("the first world shown, with nothing to send up when its programs have compiled, is drawn whole no sooner than its sky is baked") {
    Screen screen;
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    addEye(screen.scene(), {0.0f, 1.6f, 5.0f}, {0.0f, 0.5f, 0.0f});
    screen.game().engine().sceneChange().coverUntilReady();

    constexpr int COMPILED = 100000;  // Frames the programs are given; the test's time limit ends one that runs on.
    int baking = 0;
    bool bakedFirst = false;
    const int drawn = screen.game().runUntil(COMPILED, [&](int) {
        if (reached(screen, Stage::Captures)) {
            bakedFirst = !screen.gl().sky().baking();
            return true;
        }
        if (screen.gl().sky().baking()) ++baking;
        return false;
    }, 0);

    std::printf("  drawn whole in frame %d, its sky baking over %d before\n", drawn, baking);
    REQUIRE(drawn > 0);
    // Under way over frames before it, landed by then.
    CHECK(baking > 0);
    CHECK(bakedFirst);
}

TEST("a sky first asked for as the loading screen comes over a world with nothing left to send up is baked before the world is drawn whole there") {
    Screen screen;
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    addEye(screen.scene(), {0.0f, 1.6f, 5.0f}, {0.0f, 0.5f, 0.0f});
    bool& procedural = screen.scene().environment().sky.procedural;
    procedural = false;

    constexpr int COMPILED = 100000;  // As above.
    bool asked = false;
    int baking = 0;
    bool bakedFirst = false;
    const int drawn = screen.game().runUntil(COMPILED, [&](int) {
        if (!asked) {
            if (!screen.readiness().ready()) return false;
            asked = procedural = true;
            screen.game().engine().sceneChange().coverUntilReady();
            return false;
        }
        if (reached(screen, Stage::Captures)) {
            bakedFirst = !screen.gl().sky().baking();
            return true;
        }
        if (screen.gl().sky().baking()) ++baking;
        return false;
    }, 0);

    std::printf("  drawn whole in frame %d, its sky baking over %d before\n", drawn, baking);
    REQUIRE(drawn > 0);
    CHECK(baking > 0);
    CHECK(bakedFirst);
}

TEST_WITH_INFO_LOG("a light changed as a world's volume bakes behind the loading screen is play's: the screen lifts after that one bake, and the volume is lit again in play") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    EntityId lamp;
    // The volume is all this world bakes: its captures and its gathers.
    constexpr uint32_t WHOLE = 2 * 2 * 2 + static_cast<uint32_t>(GLIrradianceBaker::BOUNCES);
    const auto baked = [] { return countInLog("Irradiance volume baked"); };
    bool changed   = false;
    int bakedFirst = 0;  // The volume's bakes as the screen lifted.
    int relighting = 0;  // Frames of play a relight was under way in.
    bool lifted    = false;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        yard(scene, screen.resources());
        lamp = addLamp(scene, {0.0f, 2.5f, 2.0f}, {1.0f, 0.2f, 0.05f}, 10.0f, 8.0f);
        addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
    }, [&](int) {
        const uint32_t owed = arrival.owed();
        if (!changed && reached(screen, Stage::Captures) && owed > 0 && owed < WHOLE) {
            REQUIRE(arrival.covered());
            changed = true;
            scene.get<Light>(lamp).color = {0.05f, 0.2f, 1.0f};
        }
        if (!lifted && !arrival.covered()) {
            lifted     = true;
            bakedFirst = baked();
            slow.setSlow(false);
        }
        if (lifted && !screen.gl().bakesRest()) ++relighting;
        return lifted && relighting > 0 && screen.gl().bakesRest();
    });

    std::printf("  lit again over %d frames of play\n", relighting);
    REQUIRE(changed);
    REQUIRE(lifted);
    CHECK(bakedFirst == 1);
    CHECK(baked() == 1);
    CHECK(relighting > 0);
    CHECK(screen.gl().bakesRest());
}

TEST_WITH_INFO_LOG("a sun moved as a world starts over: its volume is lit again and its probe captured again once the sky it bakes lands, not before, and the loading screen lifts after both") {
    // The probes wait for the volume, so a probe alone is tried too: it waits for the sky itself.
    for (const bool volume : {true, false}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene   = screen.scene();
        screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        const auto kept  = [] { return countInLog("Scene replaced by the same fixed world"); };
        const int before = kept();
        int skyBaked   = 0;  // Frames its sky baked in, and whether any was in the captures' stage.
        bool amid      = false;
        uint32_t owed  = 0;  // The most steps owed in a frame of the captures' stage.
        bool lifted    = false;
        uint32_t after = 0;  // Steps owed in the frame the screen lifted in.
        arrival.playOver([&] {
            yard(scene, screen.resources());
            const glm::vec3 center(0.0f, 1.5f, 0.0f);
            if (volume) addGrid(scene, center, {2.0f, 1.0f, 2.0f}, 2);
            addProbe(scene, center);
        }, [&] { scene.environment().sky.sunElevation = 20.0f; }, [&](int) {
            const bool baking = screen.gl().sky().baking();
            lifted = !arrival.covered();
            if (baking) ++skyBaked;
            if (!lifted && reached(screen, Stage::Captures)) {
                amid = amid || baking;
                owed = std::max(owed, arrival.owed());
            }
            if (lifted) after = arrival.owed();
            return lifted;
        });

        std::printf("  its sky baked over %d frames, then %u steps owed\n", skyBaked, owed);
        REQUIRE(kept() - before == 1);
        REQUIRE(lifted);
        CHECK(skyBaked > 0);
        CHECK(!amid);
        CHECK(owed > 0);
        CHECK(after == 0);
    }
}

TEST_WITH_INFO_LOG("a baked lamp moved as a world starts over has its shadows baked before the loading screen lifts, once, though it never rests") {
    for (const bool rests : {true, false}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene   = screen.scene();
        EntityId lamp;
        const auto moveTo  = [&](float x) { scene.get<Transform>(lamp).position.x = x; };
        const auto rebakes = [] { return countInLog("Lightmaps baked again"); };
        const int before = rebakes();

        constexpr int LATER = 60;  // Frames watched past the lift.
        int lifted = 0;
        int behind = 0;
        arrival.playOver([&] {
            yard(scene, screen.resources());
            addFixed(scene, screen.resources());
            lamp = addLamp(scene, {-1.5f, 2.5f, 1.5f}, glm::vec3(1.0f), 10.0f, 6.0f);
            scene.get<Light>(lamp).shadows = LightShadows::Baked;
        }, [&] { moveTo(1.5f); }, [&](int after) {
            if (!rests) moveTo(after % 2 == 0 ? 1.5f : 1.0f);
            if (lifted == 0 && !arrival.covered()) {
                lifted = after;
                behind = rebakes() - before;
            }
            return lifted > 0 && after >= lifted + LATER;
        }, 1);

        std::printf("  lifted %d frames on, its channel baked %d time(s) before\n", lifted, behind);
        REQUIRE(lifted > 0);
        CHECK(behind == 1);
        CHECK(rebakes() - before == 1);
    }
}

TEST_WITH_INFO_LOG("a baked lamp put into a world as it starts over, its fixed world kept, has the lightmaps baked whole before the loading screen lifts") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // A bake from nothing, or one again for the lights that changed.
    const auto baked = [] { return countInLog("Lightmaps baked"); };
    int before  = 0;
    int behind  = 0;  // Bakes ended behind the screen.
    bool lifted = false;
    arrival.playOver([&] {
        yard(scene, screen.resources());
        addFixed(scene, screen.resources());
    }, [&] {
        before = baked();
        const EntityId lamp = addLamp(scene, {1.5f, 2.5f, 1.5f}, glm::vec3(1.0f), 10.0f, 6.0f);
        scene.get<Light>(lamp).shadows = LightShadows::Baked;
    }, [&](int) {
        lifted = !arrival.covered();
        if (lifted) behind = baked() - before;
        return lifted;
    });

    REQUIRE(countInLog("Scene replaced by the same fixed world") == 1);
    REQUIRE(lifted);
    CHECK(behind == 1);
}

TEST("a world that bakes a volume, lightmaps or a probe alone shows no sooner than it is baked, the frames' work spent as the bake begins") {
    enum class Bakes { Volume, Lightmaps, Probe };
    for (const Bakes bakes : {Bakes::Volume, Bakes::Lightmaps, Bakes::Probe}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene = screen.scene();
        SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        int began = 0;
        bool lifted = false;
        bool rested = false;  // As the screen lifted.
        arrival.play([&] { yard(scene, screen.resources()); }, [&] {
            yard(scene, screen.resources());
            if (bakes == Bakes::Volume)    addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
            if (bakes == Bakes::Lightmaps) addFixed(scene, screen.resources());
            if (bakes == Bakes::Probe)     addProbe(scene, {0.0f, 1.5f, 0.0f});
        }, [&](int after) {
            if (began == 0 && reached(screen, Stage::Captures)) began = after;
            // Its first pieces are taken by then.
            if (began > 0 && after > began + static_cast<int>(FrameWork::PROGRESS_FRAMES)) slow.setSlow(false);
            lifted = !arrival.covered();
            rested = screen.gl().bakesRest();
            return lifted;
        });

        REQUIRE(lifted);
        CHECK(rested);
    }
}

TEST("settings that change how the passes draw in every frame hold no loading screen: it waits for the stand-ins owed as their stage opened") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // Slow, so a round of stand-ins outlasts many changes.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    RenderSettings look = screen.graphics().settings();
    uint32_t owed = 0;      // What the last frame of their stage left.
    int waited    = 0;      // Frames of their stage.
    bool rose     = false;  // Whether a change added to what is owed.
    bool lifted = false;
    const auto world = [&] { yard(screen.scene(), screen.resources()); };
    arrival.play(world, world, [&](int) {
        const ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
        if (arriving && arriving->stage() == Stage::StandIns) {
            rose = waited > 0 && arriving->left() > owed;
            owed = arriving->left();
            ++waited;
        }
        if (reached(screen, Stage::Gathered)) slow.setSlow(false);
        look.bloom = !look.bloom;
        screen.graphics().set(look);
        lifted = !arrival.covered();
        return lifted || rose;
    });

    std::printf("  the stand-ins waited for over %d frames\n", waited);
    REQUIRE(waited > 1);
    CHECK(!rose);
    CHECK(lifted);
}

namespace {

enum class Has { Volume, Lightmap, Probe, Nothing };

// A test for each: all four in one outlast a test's time limit where frames are slow.
void putInThePlace(Has has) {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto world = [&](float elevation, Has bakes) {
        yard(scene, screen.resources());
        scene.environment().sky.sunElevation = elevation;
        if (bakes == Has::Volume)   addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
        if (bakes == Has::Lightmap) addFixed(scene, screen.resources());
        if (bakes == Has::Probe)    addProbe(scene, {0.0f, 1.5f, 0.0f});
    };
    int replaced = 0;
    int lifted   = 0;
    bool rested  = false;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        world(60.0f, has == Has::Nothing ? Has::Volume : has);
    }, [&](int after) {
        if (replaced == 0) {
            if (!reached(screen, Stage::Captures) || arrival.owed() == 0) return false;
            REQUIRE(arrival.covered());
            replaced = after;
            scene.clear();
            world(20.0f, has);
            slow.setSlow(false);
            return false;
        }
        if (arrival.covered()) return false;
        lifted = after;
        rested = screen.gl().bakesRest();
        return true;
    });

    std::printf("  replaced in frame %d, lifted in frame %d\n", replaced, lifted);
    REQUIRE(replaced > 0);
    REQUIRE(lifted > 0);
    CHECK(rested);
}

} // namespace

TEST_WITH_INFO_LOG("a world with a volume put in the place of one whose volume is baking behind the loading screen, no cover asked for it, has its own baked before the screen lifts") {
    putInThePlace(Has::Volume);
}

TEST_WITH_INFO_LOG("a world with a lightmap put in the place of one whose lightmap is baking behind the loading screen, no cover asked for it, has its own baked before the screen lifts") {
    putInThePlace(Has::Lightmap);
}

TEST_WITH_INFO_LOG("a world with a probe put in the place of one whose probe is baking behind the loading screen, no cover asked for it, has its own baked before the screen lifts") {
    putInThePlace(Has::Probe);
}

TEST_WITH_INFO_LOG("a world with nothing to bake put in the place of one whose volume is baking behind the loading screen, no cover asked for it, lifts the screen with no bake left") {
    putInThePlace(Has::Nothing);
}

TEST_WITH_INFO_LOG("a probe added in every frame and another probe resolution set in each hold no loading screen: the probes the world had are baked behind it, once each, and the rest is play's") {
    Arriving arrival;
    Screen& screen     = arrival.screen;
    constexpr int HAD  = 2;
    constexpr int MOST = 300;  // The most frames it is given.
    const auto baked = [] { return countInLog("Reflection probe baked"); };
    // The world's probe @p i stands at x = 2 i, z = 0; each added since stands further along z.
    const auto at = [](int i) { return glm::vec3(2.0f * static_cast<float>(i), 1.0f, 0.0f); };
    const auto bakedAt = [&](int i) {
        char place[64];
        std::snprintf(place, sizeof(place), "a face, at (%.1f, %.1f, %.1f)", at(i).x, at(i).y, at(i).z);
        return countInLog(place);
    };
    RenderSettings look = screen.graphics().settings();
    int lifted = 0;
    int behind = 0;                    // Bakes as the screen lifted.
    std::vector<int> bakesOf(HAD, 0);  // Of them, each of the world's probes'.
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        yard(screen.scene(), screen.resources());
        for (int i = 0; i < HAD; ++i) addProbe(screen.scene(), at(i));
    }, [&](int after) {
        if (!arrival.covered()) {
            lifted = after;
            behind = baked();
            for (int i = 0; i < HAD; ++i) bakesOf[static_cast<size_t>(i)] = bakedAt(i);
            return true;
        }
        look.probeResolution = RenderSettings::PROBE_RESOLUTIONS[after % 2];
        screen.graphics().set(look);
        if (reached(screen, Stage::Captures)) addProbe(screen.scene(), {0.0f, 1.0f, 0.1f * static_cast<float>(after)});
        return after == MOST;
    });

    std::printf("  lifted %d frames on\n", lifted);
    CHECK(lifted > 0);
    CHECK(behind == HAD);
    for (const int bakes : bakesOf) CHECK(bakes == 1);
}

TEST("a world that arrives while its window is minimized keeps its screen until the window is back, and is up, warmed and baked before it shows") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    constexpr int MINIMIZED = 60;
    Room room;
    int lifted  = 0;
    bool rested = false;
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        litRoom(screen, room, {1.0f, 0.2f, 0.1f}, true);
        screen.chrome().viewport = {0, 0, 0, 0};
    }, [&](int after) {
        if (after == MINIMIZED) screen.chrome().viewport = {0, 0, WIDTH, HEIGHT};
        if (arrival.covered()) return false;
        lifted = after;
        rested = screen.gl().bakesRest();
        return true;
    });

    std::printf("  lifted %d frames after the window was back\n", lifted - MINIMIZED);
    CHECK(lifted > MINIMIZED);
    CHECK(screen.gl().warming().done() > 0);
    CHECK(rested);
}

TEST_WITH_INFO_LOG("a sun that never stops, its shadows baked, holds no loading screen: its volume and its probe are baked once behind it, as a light that never settles is owed nothing more") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // Slow until the world is drawn whole, so its sky is under way at every frame's end; then at speed for the lightmaps.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    bool lifted    = false;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        yard(scene, screen.resources());
        addFixed(scene, screen.resources());
        scene.forEach<Light>([](EntityId, Light& light) { light.shadows = LightShadows::Baked; });
        addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
        addProbe(scene, {0.0f, 1.5f, 0.0f});
    }, [&](int after) {
        // A degree a frame, past a step of the sun's (sunStep), up and down the sky.
        scene.environment().sky.sunElevation = 20.0f + static_cast<float>(std::abs(after % 80 - 40));
        if (reached(screen, Stage::Captures)) slow.setSlow(false);
        lifted = !arrival.covered();
        return lifted;
    }, 1);

    REQUIRE(lifted);
    CHECK(countInLog("Irradiance volume baked") == 1);
    CHECK(countInLog("Reflection probe baked") == 1);
}

TEST_WITH_INFO_LOG("behind the loading screen a world whose frames' work is spent before the renderer runs still goes up, has its sky baked, is drawn whole and has its light baked, each of the frame's jobs taking a smallest piece each few frames: the sky's steps go on while uploads remain") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    // Slow until the world is drawn whole; then at speed for the lightmaps.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    constexpr uint32_t LOOKS = 8;  // Cubes of a material each, each a slice of the warming's.

    int made = 0;  // The last frame before the first warmed slice.
    int drawn = 0;
    int amid = 0;  // Frames with uploads left in which a step was done: the sky's, as nothing else steps till they are up.
    uint32_t since   = 0;  // Frames in a row with no sky step before the world was drawn whole, and the most.
    uint32_t longest = 0;
    uint32_t stepped = 0;  // The sky's steps done at the last frame's end.
    bool lifted = false;
    uint32_t done = 0;
    arrival.play([&] { yard(scene, r); }, [&] {
        yard(scene, r);
        addFixed(scene, r);
        scene.environment().sky.sunElevation = 20.0f;
        const Shapes shapes(r);
        for (uint32_t i = 0; i < LOOKS; ++i) {
            const MaterialHandle look = material(r, "test:look" + std::to_string(i), glm::vec3(0.5f));
            place(scene, shapes.cube, look, {0.01f * static_cast<float>(i), 0.3f, -3.0f}, glm::vec3(0.1f));
        }
        for (uint32_t i = 0; i < 12; ++i) {
            const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
            texture(r, "test:map" + std::to_string(i), 512, TextureUsage::Color, white);
        }
        addGrid(scene, {0.0f, 1.5f, 0.0f}, {2.0f, 1.0f, 2.0f}, 2);
        addProbe(scene, {0.0f, 1.5f, 0.0f});
    }, [&](int after) {
        const RenderReadiness now = screen.readiness();
        if (now.uploads > 0 && now.done > done) ++amid;
        done = now.done;
        const GLSky& sky     = screen.gl().sky();
        const uint32_t steps = sky.baking() ? sky.progress().done : 0;
        if (drawn == 0 && sky.baking()) {
            since   = steps > stepped ? 0 : since + 1;
            longest = std::max(longest, since);
        }
        stepped = steps;
        if (drawn == 0 && screen.gl().warming().done() == 0) made = after;
        if (drawn == 0 && reached(screen, Stage::Captures)) {
            drawn = after;
            slow.setSlow(false);
        }
        lifted = !arrival.covered();
        return lifted;
    });

    const uint32_t warmed = screen.gl().warming().done();
    std::printf(
        "  made by frame %d, %u things drawn whole by %d; %d sky steps amid uploads, %u frames apart\n",
        made,
        warmed,
        drawn,
        amid,
        longest
    );
    REQUIRE(lifted);
    CHECK(made > 0);
    CHECK(amid > 0);
    // A smallest piece of each job with work each FrameWork::PROGRESS_FRAMES + 1 frames: a step of the sky's, a thing of the warming's.
    CHECK(longest <= FrameWork::PROGRESS_FRAMES);
    CHECK(drawn - made <= static_cast<int>((FrameWork::PROGRESS_FRAMES + 1) * warmed));
    CHECK(countInLog("Irradiance volume baked") == 1);
    CHECK(countInLog("Reflection probe baked") == 1);
    CHECK(countInLog("Lightmaps baked:") >= 1);
}
