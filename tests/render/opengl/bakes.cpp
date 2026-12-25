// What the renderer keeps between frames is kept only while it holds: a changed scene draws as one that started so.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "vkm_opengl/core/gl.h"

#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "gl_backend.h"
#include "io/asset/engine_assets.h"
#include "io/project/render_settings.h"
#include "offline/capture/gl_cube_convolver.h"
#include "offline/gl_capture_settle.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_probe_baker.h"
#include "offline/gl_probe_manager.h"
#include "offline/gl_shaded_region.h"
#include "storage/light/gl_probe_array.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/arrival.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr const char* FOLLOWED =
    "a sun moved over a baked room: once the sky, the volume, the probe and the lightmaps have followed it, the frame is the one a fresh start draws";

constexpr const char* WALKED =
    "after a walk out and back, a fixed lamp moved and the probe moved, the frame is the one a fresh start draws";

constexpr const char* UPLOADED =
    "a world's bakes wait for its assets to go up: a tiled room that arrives behind more uploads than a frame takes draws as a fresh start does";

constexpr const char* CUT_SHORT =
    "a relight cut short by the volume moved and put back is asked for again: the frame is the one a fresh start draws";

constexpr const char* UNSHADED =
    "a tower far outside a baked room's region, between its window and the sun, goes in play: once the volume and the probe have followed, the frame is the one a fresh start without it draws";

constexpr const char* UNSHADED_PROBE =
    "a tower far outside a room's region, between its window and the sun, goes in play: once the room's probe, in no volume, has followed, the frame is the one a fresh start without it draws";

constexpr int TICKS   = 16;    ///< Ticks a frame while a room's bakes follow a change.
constexpr int RESTING = 3000;  ///< The most frames a room's bakes are given to rest after a change.

// Returns the next frame, which draws what they last made.
Picture rested(Screen& screen, int from, const std::function<void(int frame)>& each) {
    Picture shown;
    int restedIn = 0;
    screen.play(from + RESTING, [&](int frame) {
        if (each) each(frame);
        if (restedIn > 0) {
            shown = screen.picture();
            screen.finish();
        } else if (frame > from && screen.gl().bakesRest()) {
            restedIn = frame;
        }
    }, TICKS);
    REQUIRE(restedIn > 0);
    return shown;
}

// Stale indirect light moves every pixel by a level or less, so the mean is held to what SAME_SHARE of the pixels wholly apart would make.
void checkSame(const Picture& seen, const Picture& expected) {
    REQUIRE(seen.width == WIDTH);
    REQUIRE(expected.width == WIDTH);
    const float apart = differing(seen, expected);
    const float mean  = meanApart(seen, expected);
    std::printf("  %.4f of the frame apart, %.3f levels on average\n", apart, mean);
    CHECK(apart <= SAME_SHARE);
    CHECK(mean <= SAME_SHARE * 255.0f);
}

void moved(Scene& scene, const Room& room) {
    scene.get<Transform>(room.lamp).position  = {3.2f, 3.0f, -3.2f};
    scene.get<Transform>(room.probe).position = {0.5f, 2.0f, 0.5f};
}

void tileWall(Scene& scene, ResourceManager& r, uint32_t tiles) {
    const MeshHandle tile     = r.add(engineShape(EngineShapes::CUBE), "test:tile");
    constexpr uint32_t ACROSS = 12;
    for (uint32_t i = 0; i < tiles; ++i) {
        const std::string name = "test:tile" + std::to_string(i);
        const float hue = glm::fract(0.618f * static_cast<float>(i));
        const glm::vec4 color(hue, 1.0f - hue, 0.5f + 0.5f * std::sin(9.0f * hue), 1.0f);
        const auto solid = [color](uint32_t, uint32_t) { return color; };
        MaterialAsset painted;
        painted.albedoTexture = texture(r, name + ":map", 512, TextureUsage::Color, solid);
        const MaterialHandle look = r.add(std::move(painted), name);
        const float column = static_cast<float>(i % ACROSS);
        const float row    = static_cast<float>(i / ACROSS);
        const glm::vec3 at(-3.3f + 0.6f * column, 0.4f + 0.45f * row, -3.95f);
        scene.get<Mesh>(place(scene, tile, look, at, {0.5f, 0.4f, 0.05f})).movable = false;
    }
}

void switchOn(Scene& scene) {
    addLamp(scene, {-2.0f, 3.2f, -2.0f}, glm::vec3(1.0f), 60.0f, 12.0f);
}

// Raises a fixed block between the sun and the room's window, outside all that the room's captures read.
EntityId raiseTower(Screen& screen, MaterialHandle look) {
    Scene& scene = screen.scene();
    const glm::vec3 window(4.2f, 1.4f, 0.25f);
    const glm::vec3 at    = window + 60.0f * scene.environment().sunDirection();
    const EntityId  tower = place(scene, Shapes(screen.resources()).cube, look, at, glm::vec3(6.0f));
    scene.get<Mesh>(tower).movable = false;
    return tower;
}

void towerGoes(const char* name, bool withVolume) {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    if (!withVolume) scene.destroyEntity(room.volume);
    if (isFreshStart()) {
        keepFreshStart(screen.shot());
        return;
    }

    const EntityId tower = raiseTower(screen, material(screen.resources(), "test:tower", glm::vec3(0.5f)));
    const Picture followed = rested(screen, UNDER_WAY, [&](int frame) {
        if (frame == UNDER_WAY) scene.destroyEntity(tower);
    });

    checkSame(followed, freshStart(name));
}

std::set<GLuint> g_baking;           // The programs of the bake a test watches.
int              g_bakeDraws   = 0;  // Their draws and dispatches while a DrawHook looks.
std::set<GLuint> g_otherBaking;      // Another bake's programs, counted apart.
int              g_otherDraws  = 0;

void lookForBake() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    if (current > 0 && g_baking.count(static_cast<GLuint>(current)) > 0) ++g_bakeDraws;
    if (current > 0 && g_otherBaking.count(static_cast<GLuint>(current)) > 0) ++g_otherDraws;
}

EntityId addProbe(Scene& scene, const glm::vec3& at, float half) {
    const EntityId id = scene.createEntity();
    Transform placed;
    placed.position = at;
    scene.add(id, placed);
    ReflectionProbe probe;
    probe.halfExtents = glm::vec3(half);
    scene.add(id, probe);
    return id;
}

const glm::vec3 WARM(1.0f, 0.2f, 0.05f);
} // namespace

TEST(WALKED) {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    if (isFreshStart()) {
        moved(scene, room);
        keepFreshStart(screen.shot());
        return;
    }

    // The eye walks out and round, so the cascades and reused tiles move; the lamp and the probe move meanwhile.
    Transform& eye = scene.get<Transform>(room.eye);
    const Transform start = eye;
    constexpr int WALK = 60, BACK = 120;
    const Picture walked = rested(screen, BACK, [&](int frame) {
        if (frame <= WALK) {
            const float t = static_cast<float>(frame) / WALK;
            const glm::vec3 away(-2.8f * std::sin(glm::pi<float>() * t), 0.0f, 10.0f * t);
            const glm::quat turn = glm::angleAxis(glm::two_pi<float>() * t, glm::vec3(0.0f, 1.0f, 0.0f));

            eye.position = start.position + away;
            eye.rotation = start.rotation * turn;
        }
        if (frame == WALK / 2) moved(scene, room);
        if (frame == BACK) {
            eye = start;
            screen.freezeUntilReady();
        }
    });
    const RenderReadiness settled = screen.readiness();

    CHECK(settled.ready());
    checkSame(walked, freshStart(WALKED));
}

TEST(FOLLOWED) {
    Screen screen;
    Scene& scene = screen.scene();
    plainRoom(screen);
    const auto lower = [&] { scene.environment().sky.sunElevation = 20.0f; };
    if (isFreshStart()) {
        lower();
        keepFreshStart(screen.shot());
        return;
    }

    const Picture followed = rested(screen, UNDER_WAY, [&](int frame) {
        if (frame == UNDER_WAY) lower();
    });

    checkSame(followed, freshStart(FOLLOWED));
}

TEST(UNSHADED) {
    const bool withVolume = true;
    towerGoes(UNSHADED, withVolume);
}

TEST(UNSHADED_PROBE) {
    const bool withVolume = false;
    towerGoes(UNSHADED_PROBE, withVolume);
}

namespace {

constexpr uint32_t BAND_SIDE = 512;  // A texture of one band.
static_assert(BAND_SIDE * BAND_SIDE * 4 == BAND_BYTES, "four channels of a byte");

// A test for each load: all three in one outlast a test's time limit where frames are slow.
void bakedAgainWhileCommitted(uint32_t count, uint32_t side, bool moved) {
    struct Bake {
        bool begun  = false;
        bool ended  = false;
        int  queued = 0;
    };
    constexpr int MOST = 2000;
    Screen screen;
    const Room room = plainRoom(screen);
    std::vector<TextureHandle> written;
    Bake bake;
    screen.play(MOST, [&](int frame) {
        ResourceManager& r = screen.resources();
        if (frame == 1) {
            const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
            for (uint32_t i = 0; i < count; ++i) {
                written.push_back(texture(r, "test:written" + std::to_string(i), side, TextureUsage::Color, white));
            }
            if (moved) screen.scene().get<Transform>(room.volume).position.x += 0.5f;
            else       screen.scene().environment().sky.sunElevation += 20.0f;
        } else {
            const bool rests = screen.gl().bakesRest();
            bake.queued += screen.readiness().uploads > 0 ? 1 : 0;
            bake.begun   = bake.begun || !rests;
            bake.ended   = bake.begun && rests;
            if (bake.ended) screen.finish();
        }
        for (const TextureHandle& each : written) r.commit(each);
    }, TICKS);
    CHECK(bake.ended);
    CHECK(bake.queued > 1);
}

} // namespace

TEST("a room's light is baked again as its volume moves while textures no one sees, more than a frame sends up, are committed every frame") {
    const bool moved = true;
    bakedAgainWhileCommitted(2 * REGION_BANDS, BAND_SIDE, moved);
}

TEST(CUT_SHORT) {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    if (isFreshStart()) {
        switchOn(scene);
        keepFreshStart(screen.shot());
        return;
    }

    // Moving the volume cuts the lamp's relight short, and moving it back asks no bake, so only a relight asked anew lights the bounce.
    Transform& box = scene.get<Transform>(room.volume);
    constexpr int PUT_BACK = 3;
    const Picture relit = rested(screen, PUT_BACK, [&](int frame) {
        if (frame == 1) switchOn(scene);
        if (frame == 2) box.position.x += 0.5f;
        if (frame == PUT_BACK) box.position.x -= 0.5f;
    });
    const RenderReadiness readiness = screen.readiness();

    CHECK(readiness.ready());
    checkSame(relit, freshStart(CUT_SHORT));
}

TEST("a probe whose light changes every frame is refreshed once its rest is over, no sooner and no later than its steps take") {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    // So the probe's refreshes are the bakes' only work.
    scene.destroyEntity(room.volume);
    // A lamp behind the eye, out of the chrome ball's reach: the ball shows it only through the probe.
    Light& lamp     = scene.get<Light>(addLamp(scene, {2.6f, 1.6f, 3.9f}, {1.0f, 0.2f, 0.1f}, 0.0f, 1.5f));
    const Rect ball = Rect::around(pixelOf(scene, room.eye, {1.0f, 0.6f, -1.0f}), 10);
    // No screen-space reflections, so the ball reflects the probe alone.
    RenderSettings settings = screen.graphics().settings();
    settings.ssr = false;
    screen.graphics().set(settings);

    // A refresh takes a step a frame at the least.
    const int prefilter = GLProbeArray::prefilterOf(static_cast<int>(settings.probeResolution));
    const int steps     = GLProbeBaker::CAPTURE_STEPS
        + static_cast<int>(GLCubeConvolver::slices(prefilter, GLProbeArray::PREFILTER_MIPS).size());
    constexpr int TICKS_A_SECOND = 60;
    constexpr int LOOK_EVERY     = 2;
    const int soonest = static_cast<int>(CAPTURE_REST * TICKS_A_SECOND) - LOOK_EVERY;
    const int latest  = static_cast<int>(CAPTURE_REST * TICKS_A_SECOND) + steps + LOOK_EVERY;

    // Once under way, a frame a tick and the lamp brighter each frame.
    constexpr size_t REFRESHES = 4;
    std::vector<int> refreshed;
    float shown = -1.0f;
    screen.play(UNDER_WAY + static_cast<int>(REFRESHES) * latest, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after < 0) {
            screen.game().clock().requestStep(249);
            return;
        }
        lamp.intensity = 0.2f * static_cast<float>(after);
        if (after % LOOK_EVERY != 0) return;
        const float now = luminance(screen.picture().mean(ball));
        if (shown >= 0.0f && now > shown + 0.5f) refreshed.push_back(after);
        shown = now;
        if (refreshed.size() == REFRESHES) screen.finish();
    });

    std::printf("  refreshed at frames");
    for (const int frame : refreshed) std::printf(" %d", frame);
    std::printf("\n");
    REQUIRE(refreshed.size() == REFRESHES);
    for (size_t i = 1; i < refreshed.size(); ++i) {
        CHECK(refreshed[i] - refreshed[i - 1] > soonest);
        CHECK(refreshed[i] - refreshed[i - 1] <= latest);
    }
}

TEST(UPLOADED) {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    screen.drawAt(GraphicsPreset::Performance);
    // Each map is at least one piece of the uploads and a slowed frame takes at most one, so a bake that did not wait would begin before the last is up.
    constexpr uint32_t TILES = 9;
    if (isFreshStart()) {
        // In view and uncovered, so every map goes up in the first frame.
        plainRoom(screen);
        tileWall(scene, r, TILES);
        keepFreshStart(screen.shot());
        return;
    }

    // The room, then the tiled room behind the loading screen under the same sky, so only its maps hold the bakes.
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    // Takes the covered frames' share before the renderer while the tiles go up.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    slow.setSlow(false);
    plainRoom(screen);
    constexpr int ARRIVED = 4, LIFTED = 10, MOST = 2000;  // LIFTED: frames after the cover is gone.
    uint32_t waiting = 0;  // Steps owed as the uploads began.
    uint32_t most    = 0;
    int uploading = 0;
    int still     = 0;
    Picture shown;
    screen.play(MOST, [&](int frame) {
        if (frame == ARRIVED) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            plainRoom(screen);
            tileWall(scene, r, TILES);
            slow.setSlow(true);
        }
        const RenderReadiness now = screen.readiness();
        if (frame > ARRIVED && now.uploads > 0) {
            if (uploading == 0) waiting = now.total;
            most      = std::max(most, now.total);
            uploading = frame - ARRIVED;
        }
        if (uploading > 0 && now.uploads == 0) slow.setSlow(false);
        still = frame > ARRIVED && reached(screen, ArrivalStages::Stage::Over) && now.ready() ? still + 1 : 0;
        if (still == LIFTED) {
            shown = screen.picture();
            screen.finish();
        }
    }, TICKS);
    std::printf("  uploads for %d frames, %u steps owed as they began, %u most\n", uploading, waiting, most);
    REQUIRE(uploading >= static_cast<int>(TILES));
    REQUIRE(still == LIFTED);
    CHECK(most == waiting);

    checkSame(shown, freshStart(UPLOADED));
}

TEST("a probe placed in play by a layered material no eye has seen captures the material's layers: it shows the same once the material is committed again") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Room room = plainRoom(screen);
    scene.destroyEntity(room.volume);
    scene.forEach<Light>([&](EntityId, Light& light) { light.shadows = LightShadows::Live; });
    const Transform back = scene.get<Transform>(room.eye);
    Transform away = back;
    away.position = {-3.5f, 1.7f, 0.0f};
    away.rotation = glm::quatLookAt(glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.get<Transform>(room.eye) = away;

    constexpr int FOLLOWED_IN = 400;  // Frames after a change before a rest counts as the end of its bakes.
    constexpr int TURNED_IN   = 8;    // Frames after the eye's turn back before the picture, which asks no bake.
    enum class Step { Placed, Turned, Committed, Done };
    MaterialHandle layered;
    Picture first;
    Picture again;
    Step next  = Step::Placed;
    int  since = 0;  // the frame the last step was taken after
    screen.play(3 * RESTING, [&](int frame) {
        if (frame < since + (next == Step::Committed ? TURNED_IN : FOLLOWED_IN) || !screen.gl().bakesRest()) return;
        if (next != Step::Placed && screen.readiness().uploads > 0) return;
        since = frame;
        switch (next) {
            case Step::Placed: {
                const Transform at = scene.get<Transform>(room.probe);
                const ReflectionProbe looks = scene.get<ReflectionProbe>(room.probe);
                // Another probe in the place of the room's, which has no bake to keep.
                const EntityId fresh = scene.createEntity();
                scene.destroyEntity(room.probe);
                scene.add(fresh, at);
                scene.add(fresh, looks);
                const auto light = [](uint32_t, uint32_t) { return glm::vec4(0.9f, 0.9f, 0.9f, 1.0f); };
                const auto half  = [](uint32_t, uint32_t) { return glm::vec4(0.5f, 0.5f, 0.0f, 0.0f); };
                MaterialAsset look;
                look.layers[0] = look.layers[1] = material(r, "test:red_layer", {0.9f, 0.05f, 0.05f});
                r.edit(look.layers[0]).albedoTexture = texture(r, "test:red_map", 64, TextureUsage::Color, light);
                r.commit(look.layers[0]);
                look.layerWeights = texture(r, "test:weights", 4, TextureUsage::Data, half);
                layered           = r.add(std::move(look), "test:layered");
                const MeshHandle box = r.add(engineShape(EngineShapes::CUBE), "test:box");
                scene.get<Mesh>(place(scene, box, layered, {3.6f, 1.6f, -1.5f}, {0.4f, 3.0f, 4.0f})).movable = false;
                next = Step::Turned;
                break;
            }
            case Step::Turned:
                scene.get<Transform>(room.eye) = back;
                next = Step::Committed;
                break;
            case Step::Committed:
                first = screen.picture();
                r.commit(layered);
                next = Step::Done;
                break;
            case Step::Done:
                again = screen.picture();
                screen.finish();
                break;
        }
    }, TICKS);

    checkSame(first, again);
}

TEST_WITH_INFO_LOG("a probe and a volume moved together in play: the probe takes no step of its bake while the volume, which lights what it captures, owes its own, and is baked once, after it") {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    const DrawHook hook{lookForBake};
    const auto volumes = [] { return countInLog("Irradiance volume baked"); };
    const auto probes  = [] { return countInLog("Reflection probe baked"); };
    int before[2] = {};  // The volume's bakes and the probe's before they moved.
    int owing     = 0;   // Frames from the move to the volume's bake, and those of them that took a step of the probe's.
    int stepped   = 0;
    const Picture shown = rested(screen, 1, [&](int frame) {
        const int drawn = std::exchange(g_bakeDraws, 0);
        if (frame == 1) {
            before[0] = volumes();
            before[1] = probes();
            scene.get<Transform>(room.probe).position.x += 0.5f;
            scene.get<Transform>(room.volume).position.x += 0.5f;
            // What a probe's bake alone draws with while the sky is at rest.
            g_baking = programsIn("offline/ibl/");
            g_baking.merge(programsIn("offline/probe_sky"));
            g_bakeDraws = 0;
            return;
        }
        if (volumes() > before[0]) return;
        ++owing;
        stepped += drawn > 0 ? 1 : 0;
    });

    std::printf("  the volume was baked %d frames on, %d of them took a step of the probe's\n", owing, stepped);
    CHECK(owing > 0);
    CHECK(stepped == 0);
    CHECK(volumes() == before[0] + 1);
    CHECK(probes() == before[1] + 1);
    CHECK(shown.width == WIDTH);
}

namespace {

// A test for each: all four in one outlast a test's time limit where frames are slow.
void movedAsItStartsOver(bool again, bool probe) {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    Room room;
    const auto moved = [&]() -> Transform& {
        return scene.get<Transform>(probe ? room.probe : room.volume);
    };
    const char* baked = probe ? "Reflection probe baked" : "Irradiance volume baked";
    const glm::vec3 off(0.5f, 0.0f, 0.0f);
    glm::vec3 home(0.0f);
    int before = -1;
    int behind = 0;  // Its bakes behind the screen.
    FromTheLift held;
    // Half a meter off as the world ran, then started over at home, or half way there and home by the first tick.
    arrival.playOver([&] {
        litRoom(screen, room, WARM, false);
        home = moved().position;
        moved().position = home + off;
    }, [&] { moved().position = again ? home + 0.5f * off : home; }, [&](int after) {
        if (before < 0) before = countInLog(baked);
        if (after == 1) moved().position = home;
        if (held.lifted == 0 && arrival.covered()) behind = countInLog(baked) - before;
        return held.look(arrival, after);
    });
    std::printf("  moved again: %d: %s %d time(s) behind the screen\n", again, baked, behind);
    CHECK(behind == 1);
    held.check(scene, room);
}

} // namespace

TEST_WITH_INFO_LOG("a probe moved as a world starts over, its fixed world kept, is baked again once before the loading screen lifts: the room holds still from the lift") {
    const bool again = false;
    const bool probe = true;
    movedAsItStartsOver(again, probe);
}

TEST_WITH_INFO_LOG("a volume moved as a world starts over, its fixed world kept, is baked again once before the loading screen lifts: the room holds still from the lift") {
    const bool again = false;
    const bool probe = false;
    movedAsItStartsOver(again, probe);
}

TEST("a world's draws read its objects' places in the lightmaps, not those the lightmaps' bake drew last with, as the objects change their places after it") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    EntityId first;
    int since = 0;  // Frames of play its bakes have rested in.
    std::string bound;
    Room room;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        const Shapes shapes(screen.resources());
        first = place(scene, shapes.cube, material(screen.resources(), "test:first", glm::vec3(0.5f)), {0.0f, 0.5f, 40.0f}, glm::vec3(0.3f));
        litRoom(screen, room, WARM, true);
    }, [&](int) {
        if (arrival.covered() || !screen.gl().bakesRest()) return false;
        // Every object after it then has another index.
        if (++since == 3) scene.destroyEntity(first);
        if (since < 8) return false;
        GLint buffer = 0;
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP, &buffer);
        char label[128] = {};
        glGetObjectLabel(GL_BUFFER, static_cast<GLuint>(buffer), sizeof(label), nullptr, label);
        bound = label;
        return true;
    });
    std::printf("  bound: %s\n", bound.c_str());
    REQUIRE(screen.gl().lightmaps().any());
    CHECK(!bound.empty());
    CHECK(bound != "lightmap_drawn_places");
}

namespace {

// Moves @p lamp along a wall, @p off from it, and checks that the wall lights a ball in a volume alike all the while.
void lightsAlikeAlongWall(Light lamp, float off) {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    screen.drawAt(GraphicsPreset::Performance);
    // Night, so that the lamp is nearly all the light.
    scene.environment().sky.sunElevation = -30.0f;
    const Shapes shapes(r);
    const MaterialHandle white = material(r, "test:white", glm::vec3(0.8f), 1.0f);
    scene.get<Mesh>(place(scene, shapes.cube, white, {0.0f, 0.0f, -4.1f}, {16.0f, 16.0f, 0.2f})).movable = false;
    place(scene, shapes.sphere, white, glm::vec3(0.0f));
    const EntityId volume = scene.createEntity();
    scene.add(volume, Transform{});
    IrradianceVolume grid;
    grid.halfExtents = {4.0f, 4.0f, 4.2f};
    grid.spacing     = 5.0f;
    scene.add(volume, grid);
    const EntityId light = scene.createEntity();
    Transform at;
    at.position = {-0.32f, 0.0f, off - 4.0f};
    scene.add(light, at);
    // It ends before the ball, so the wall alone lights the ball.
    lamp.radius  = 3.0f;
    lamp.shadows = LightShadows::None;
    scene.add(light, lamp);
    const EntityId eye = addEye(scene, {0.0f, 1.5f, -2.5f}, glm::vec3(0.0f));
    std::vector<std::function<void()>> places;
    for (int i = 1; i <= 8; ++i) {
        places.push_back([&, i] { scene.get<Transform>(light).position.x = 0.08f * float(i) - 0.32f; });
    }

    const Rect ball = Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10);
    float least = 255.0f;
    float most  = 0.0f;
    for (const Picture& frame : screen.shots(places)) {
        const float lit = luminance(frame.mean(ball));
        std::printf("  %.1f", lit);
        least = std::min(least, lit);
        most  = std::max(most, lit);
    }
    std::printf("\n");
    CHECK(least > 20.0f);
    CHECK(most < 1.1f * least);
}

} // namespace

TEST("a lamp close to a wall lights a ball in a volume alike by that wall, wherever along it the lamp hangs") {
    Light lamp;
    lamp.type      = LightType::Point;
    lamp.intensity = 20.0f;
    lightsAlikeAlongWall(lamp, 0.05f);
}

TEST("a spot's narrow beam lights a ball in a volume alike by the wall it falls on, wherever along it that is") {
    Light beam;
    beam.type           = LightType::Spot;
    beam.intensity      = 1000.0f;
    beam.innerConeAngle = glm::radians(10.0f);
    beam.outerConeAngle = glm::radians(15.0f);
    lightsAlikeAlongWall(beam, 1.0f);
}

TEST_WITH_INFO_LOG("in play a room whose material changes in every frame has its volume and its probe baked once and shown, and again only once it rests") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Room room = plainRoom(screen);
    const MaterialHandle look = material(r, "test:restless", glm::vec3(0.5f));
    scene.get<Mesh>(place(scene, Shapes(r).cube, look, {2.0f, 0.4f, -2.5f})).movable = false;
    const IrradianceVolume grid = scene.get<IrradianceVolume>(room.volume);
    const ReflectionProbe box = scene.get<ReflectionProbe>(room.probe);
    const Transform where = scene.get<Transform>(room.volume);
    const Transform at    = scene.get<Transform>(room.probe);
    const auto volumes = [] { return countInLog("Irradiance volume baked"); };
    const auto probes  = [] { return countInLog("Reflection probe baked"); };

    constexpr int CHANGING = 200;  // Frames it changes in.
    int before[2] = {};  // The volume's and the probe's bakes before the new ones, and while it changed.
    int amid[2]   = {};
    const Picture rests = rested(screen, CHANGING, [&](int frame) {
        if (frame == 1) {
            // New ones in place of the room's, with no bake of their own, while the material changes.
            before[0] = volumes();
            before[1] = probes();
            scene.destroyEntity(room.volume);
            scene.destroyEntity(room.probe);
        }
        if (frame == 2) {
            const EntityId volume = scene.createEntity();
            scene.add(volume, where);
            scene.add(volume, grid);
            const EntityId probe = scene.createEntity();
            scene.add(probe, at);
            scene.add(probe, box);
        }
        if (frame < CHANGING) {
            r.edit(look).albedo.x = 0.5f + 0.5f * std::sin(static_cast<float>(frame));
            r.commit(look);
        }
        if (frame == CHANGING) {
            amid[0] = volumes() - before[0];
            amid[1] = probes() - before[1];
        }
    });

    std::printf("  baked as it changed: the volume %d, the probe %d time(s)\n", amid[0], amid[1]);
    CHECK(amid[0] == 1);
    CHECK(amid[1] == 1);
    CHECK(volumes() - before[0] == 2);
    CHECK(probes() - before[1] == 2);
    CHECK(rests.width == WIDTH);
}

TEST_WITH_INFO_LOG("of more probes than the arrays hold, the nearest the eye for their size are baked, nearest first, and that there are more is said once, and one moved by less than its capture's texel is not baked again") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    glm::vec3 eye(0.0f);
    scene.forEach<Camera, Transform>([&](EntityId, Camera&, Transform& at) { eye = at.position; });
    const auto add = [&](float along, float half) {
        const EntityId id = scene.createEntity();
        Transform at;
        at.position = eye + glm::vec3(along, 0.0f, 0.0f);
        scene.add(id, at);
        ReflectionProbe probe;
        probe.halfExtents = glm::vec3(half);
        scene.add(id, probe);
        return id;
    };
    // The one left out stands nearer than the large one, but is a tenth of its size.
    constexpr int MOST = GLProbeArray::MAX_PROBES;
    add(20.0f, 1.0f);
    constexpr float LARGE = 10.0f;
    const EntityId large  = add(40.0f, LARGE);
    for (int i = MOST - 2; i >= 0; --i) add(static_cast<float>(i), 5.0f);

    const auto bakedAt = [&](float along) {
        char said[64];
        std::snprintf(said, sizeof(said), "at (%.1f, %.1f, %.1f)", eye.x + along, eye.y, eye.z);
        return countInLog(said);
    };
    // Each time the bakes rest the large probe moves: a quarter texel of its finest capture at its wall, then half a meter.
    const float hair = LARGE / static_cast<float>(*std::prev(std::end(RenderSettings::PROBE_RESOLUTIONS)));
    const std::array<float, 2> MOVES{0.5f * hair, 0.5f};
    std::vector<int> baked;
    const size_t nearest = logText().size();
    screen.play(RESTING, [&](int frame) {
        if (frame < 2 || !screen.gl().bakesRest()) return;
        baked.push_back(countInLog("Reflection probe baked"));
        if (baked.size() > MOVES.size()) screen.finish();
        else scene.get<Transform>(large).position.x += MOVES[baked.size() - 1];
    }, TICKS);
    CHECK(baked == std::vector<int>{MOST, MOST, MOST + 1});
    CHECK(bakedAt(20.0f) == 1);  // The row's probe there, not the small one.
    CHECK(bakedAt(40.0f) == 1);
    CHECK(countInLog("reflection probes in the scene") == 1);
    const std::string log = logText().substr(nearest);
    const size_t first    = log.find("Reflection probe baked");
    char at[64];
    std::snprintf(at, sizeof(at), "at (%.1f, %.1f, %.1f)", eye.x, eye.y, eye.z);
    CHECK(log.find(at, first) < log.find('\n', first));
}

TEST_WITH_INFO_LOG("probes put into a world in play past the room its arrays have keep the bakes from being ready until each is baked") {
    Screen screen;
    Scene& scene = screen.scene();
    plainRoom(screen);
    const auto probes = [] { return countInLog("Reflection probe baked"); };
    constexpr int ADDED = 2;  // Past the arrays of the room's one probe.
    int before = -1;
    bool readyEarly = false;
    screen.play(RESTING, [&](int frame) {
        if (before < 0) {
            if (frame <= UNDER_WAY || !screen.gl().bakesRest()) return;
            before = probes();
            for (int i = 0; i < ADDED; ++i) addProbe(scene, {2.0f * static_cast<float>(i) - 1.0f, 2.0f, 2.0f}, 1.0f);
            return;
        }
        if (probes() == before + ADDED) {
            screen.finish();
            return;
        }
        readyEarly = readyEarly || screen.readiness().ready();
    }, TICKS);

    REQUIRE(probes() == before + ADDED);
    CHECK(!readyEarly);
}
