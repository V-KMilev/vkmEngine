// How a world is readied behind the loading screen, stage by stage, until the screen lifts over a picture that holds still.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"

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

// Two probes along each axis.
void addGrid(Scene& scene, const glm::vec3& center) {
    const EntityId id = scene.createEntity();
    Transform at;
    at.position = center;
    scene.add(id, at);
    IrradianceVolume grid;
    grid.halfExtents = glm::vec3(2.0f);
    grid.spacing     = 2.0f;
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

TEST("a world shows no sooner than its light is baked") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    // The frames' work is spent as a bake begins, so the bake spans frames.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto lowSun = [&] {
        yard(scene, screen.resources());
        scene.environment().sky.sunElevation = 20.0f;
    };
    // They arrive one after the other, each with one bake that the world before it did not have.
    struct Row {
        const char*           bakes;
        std::function<void()> world;
    };
    const Row rows[] = {
        {"the first world's sky", [&] { addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 0.5f, 0.0f}); }},
        {"another sky", lowSun},
        {"a volume", [&] {
            lowSun();
            addGrid(scene, {0.0f, 1.5f, 0.0f});
        }},
        {"lightmaps", [&] {
            lowSun();
            addFixed(scene, screen.resources());
        }},
        {"a probe", [&] {
            lowSun();
            addProbe(scene, {0.0f, 1.5f, 0.0f});
        }},
    };

    constexpr int MOST = 100000;  // It only stops a hang: the first world waits for the programs to compile.
    size_t row = 0;
    int began = 0;
    bool baking = false;  // Whether its bake was seen under way.
    arrival.start(rows[0].world);
    screen.game().runUntil(MOST, [&](int frame) {
        baking = baking || !screen.gl().bakesRest();
        if (began == 0 && reached(screen, Stage::Captures)) began = frame;
        // Its first pieces are taken by then.
        if (began > 0 && frame > began + static_cast<int>(FrameWork::PROGRESS_FRAMES)) slow.setSlow(false);
        if (arrival.covered()) return false;
        std::printf("  %s:\n", rows[row].bakes);
        CHECK(baking);
        CHECK(screen.gl().bakesRest());
        if (++row == std::size(rows)) return true;
        began  = 0;
        baking = false;
        slow.setSlow(true);
        arrival.start(rows[row].world);
        return false;
    });
    CHECK(row == std::size(rows));
}

TEST_WITH_INFO_LOG("a baked room holds still from the moment its loading screen lifts, whatever changed behind it") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    // Slow, so a sky, a relight and a capture each span frames; at speed for the lightmaps once the bakes are begun.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const glm::vec3 warm(1.0f, 0.2f, 0.05f);
    const glm::vec3 cool(0.05f, 0.2f, 1.0f);
    Room room;
    EntityId lamp;
    const auto another = [&](bool withBlock) { arrival.start([&] { lamp = litRoom(screen, room, warm, withBlock); }); };
    const auto cooled  = [&] { scene.get<Light>(lamp).color = cool; };
    const auto lowered = [&] { scene.environment().sky.sunElevation = 15.0f; };
    const auto shift   = [&](EntityId moved) { scene.get<Transform>(moved).position.x += 0.5f; };
    const auto shifted = [&] {
        shift(room.volume);
        shift(room.probe);
    };

    struct Row {
        const char*           changed;
        std::function<void()> arrive;
        std::function<void()> behind  = {};       ///< Called after the first frame behind the screen.
        const char*           rebaked = nullptr;  ///< The log's line for a bake that the change asks for once.
    };
    // A world started over keeps the bakes of the row before it, so its row changes one thing since then.
    const Row rows[] = {
        {"its lamp, started over", [&] { arrival.startOver(cooled); }},
        {"its lamp since the kept captures were taken", [&] { arrival.startOver([] {}); }},
        {"its volume, started over", [&] { arrival.startOver([&] { shift(room.volume); }); }, {}, "Irradiance volume baked"},
        {"its probe, started over", [&] { arrival.startOver(shifted); }, {}, "Reflection probe baked"},
        {"its sun behind the screen, started over", [&] { arrival.startOver(shifted); }, lowered},
        {"its lamp behind the screen, another room", [&] { another(true); }, cooled},
        {"its sun behind the screen, another room", [&] { another(false); }, lowered},
    };

    size_t row  = 0;
    int arrived = 0;  // The frame the row's world arrived after; 0 while the first world plays.
    int began   = 0;
    int before  = 0;
    int behind  = 0;  // The row's bakes behind the screen.
    FromTheLift lift;
    const auto arrive = [&](int frame) {
        arrived = frame;
        began   = 0;
        before  = rows[row].rebaked ? countInLog(rows[row].rebaked) : 0;
        lift    = {};
        slow.setSlow(true);
        rows[row].arrive();
    };
    lamp = litRoom(screen, room, warm, false);
    arrival.asMade.copyFrom(scene);
    const int worlds = static_cast<int>(std::size(rows)) + 1;
    screen.play(worlds * Arriving::MOST, [&](int frame) {
        if (arrived == 0) {
            if (frame >= UNDER_WAY && screen.readiness().ready()) arrive(frame);
            return;
        }
        const int after = frame - arrived;
        const Row& now  = rows[row];
        if (after == 1 && now.behind) now.behind();
        if (began == 0 && reached(screen, Stage::Captures)) began = after;
        if (began > 0 && after == began + 4) slow.setSlow(false);
        if (now.rebaked && arrival.covered()) behind = countInLog(now.rebaked) - before;
        if (!lift.look(arrival, after)) return;
        std::printf("  %s:\n", now.changed);
        lift.check(scene, room);
        if (now.rebaked) CHECK(behind == 1);
        if (++row == std::size(rows)) screen.finish();
        else                          arrive(frame);
    }, 16);

    CHECK(row == std::size(rows));
    CHECK(countInLog("Scene replaced by the same fixed world") == 5);
}

TEST("a light that never holds still keeps no loading screen up, and play owes nothing for it") {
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
            addGrid(scene, center);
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

TEST_WITH_INFO_LOG("a world in which everything keeps changing is shown all the same, and its light follows once it rests") {
    // Frames from a change to the next: without a rest, and with one that the bakes outlast.
    for (const int every : {1, 12}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene = screen.scene();
        ResourceManager& r = screen.resources();
        // Slow, so a change comes amid each bake; at speed for the lightmaps, once the volume and the probe are baked.
        SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        const auto map = [&](const std::string& name) {
            return texture(r, name, 64, TextureUsage::Color, [](uint32_t, uint32_t) { return glm::vec4(1.0f); });
        };
        std::vector<TextureHandle> maps;
        TextureHandle written;
        EntityId lamp;
        EntityId block;
        RenderSettings look = screen.graphics().settings();
        const auto change = [&](float by) {
            scene.get<Light>(lamp).intensity     = 10.0f + 10.0f * by;
            scene.environment().sky.sunElevation = 20.0f + 20.0f * by;
            scene.get<Transform>(block).position.x = 0.5f * by;
            scene.forEach<ReflectionProbe, Transform>([&](EntityId, ReflectionProbe&, Transform& at) { at.position.x = 0.5f * by; });
            scene.forEach<IrradianceVolume, Transform>([&](EntityId, IrradianceVolume&, Transform& at) { at.position.x = 0.5f * by; });
            look.bloom = !look.bloom;
            screen.graphics().set(look);
        };
        const int before[2] = {countInLog("Irradiance volume baked"), countInLog("Reflection probe baked")};
        const auto volumes  = [&] { return countInLog("Irradiance volume baked") - before[0]; };
        const auto probes   = [&] { return countInLog("Reflection probe baked") - before[1]; };

        bool mapsUp = false;  // Whether the maps it came with were, once the screen waited for no upload.
        uint32_t queued = 0;  // What was still to go up then.
        int changes = 0;
        int lifted  = 0;
        arrival.play([&] { yard(scene, r); }, [&] {
            yard(scene, r);
            scene.forEach<Light>([](EntityId, Light& sun) { sun.shadows = LightShadows::Baked; });
            lamp = addLamp(scene, {0.0f, 2.5f, 2.0f}, glm::vec3(1.0f), 10.0f, 8.0f);
            addGrid(scene, {0.0f, 1.5f, 0.0f});
            addProbe(scene, {0.0f, 1.5f, 0.0f});
            block = place(scene, Shapes(r).cube, material(r, "test:block", glm::vec3(0.7f)), {0.0f, 0.5f, 0.0f}, glm::vec3(0.3f));
            scene.get<Mesh>(block).movable = false;
            for (int i = 0; i < 8; ++i) maps.push_back(map("test:map" + std::to_string(i)));
            written = map("test:written");
        }, [&](int after) {
            if (lifted == 0 && !arrival.covered()) {
                lifted = after;
                // Once behind the screen, as what is changed later is play's.
                CHECK(volumes() == 1);
                CHECK(probes() == 1);
                slow.setSlow(false);
                change(2.0f);
            }
            if (lifted > 0) return volumes() > 1 && probes() > 1 && screen.gl().bakesRest();
            if (queued == 0 && reached(screen, Stage::Sky)) {
                mapsUp = std::all_of(maps.begin(), maps.end(), [&](TextureHandle m) { return screen.gl().isUploaded(m, r.get(m).version()); });
                queued = screen.readiness().uploads;
            }
            if (probes() > 0) slow.setSlow(false);
            if (after % every == 0) change(static_cast<float>(++changes % 2));
            r.edit(written);
            r.commit(written);
            map("test:added" + std::to_string(after));
            return false;
        }, 1);

        std::printf("  a change every %d frames: lifted %d frames on, %u uploads queued behind the maps\n", every, lifted, queued);
        REQUIRE(lifted > 0);
        CHECK(mapsUp);
        CHECK(queued > 0u);
        CHECK(volumes() > 1);
        CHECK(probes() > 1);
        CHECK(screen.gl().bakesRest());
    }
}

TEST_WITH_INFO_LOG("a light changed as a world's volume is first lit behind the loading screen is play's: the screen lifts after that one bake, and the volume is lit again in play") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    EntityId lamp;
    // The volume is all this world bakes, and its lights are those that stood before its first gather.
    constexpr auto GATHERS = static_cast<uint32_t>(GLIrradianceBaker::BOUNCES);
    const auto baked = [] { return countInLog("Irradiance volume baked"); };
    bool changed   = false;
    int bakedFirst = 0;  // The volume's bakes as the screen lifted.
    int relighting = 0;  // Frames of play a relight was under way in.
    bool lifted    = false;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        yard(scene, screen.resources());
        lamp = addLamp(scene, {0.0f, 2.5f, 2.0f}, {1.0f, 0.2f, 0.05f}, 10.0f, 8.0f);
        addGrid(scene, {0.0f, 1.5f, 0.0f});
    }, [&](int) {
        const uint32_t owed = arrival.owed();
        if (!changed && reached(screen, Stage::Captures) && owed > 0 && owed <= GATHERS) {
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

TEST_WITH_INFO_LOG("a world with a volume put in the place of one whose volume is baking behind the loading screen, no cover asked for it, has its own baked before the screen lifts") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto world = [&](float elevation) {
        yard(scene, screen.resources());
        scene.environment().sky.sunElevation = elevation;
        addGrid(scene, {0.0f, 1.5f, 0.0f});
    };
    int replaced = 0;
    int lifted   = 0;
    bool rested  = false;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] { world(60.0f); }, [&](int after) {
        if (replaced == 0) {
            if (!reached(screen, Stage::Captures) || arrival.owed() == 0) return false;
            REQUIRE(arrival.covered());
            replaced = after;
            scene.clear();
            world(20.0f);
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
        addGrid(scene, {0.0f, 1.5f, 0.0f});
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
