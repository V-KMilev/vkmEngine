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

constexpr const char* WALKED =
    "after a walk out and back, a fixed lamp moved and the probe moved, the frame is the one a fresh start draws";

constexpr const char* UPLOADED =
    "a world's bakes wait for its assets to go up: a tiled room that arrives behind more uploads than a frame takes draws as a fresh start does";

constexpr const char* CUT_SHORT =
    "a relight cut short by the volume moved and put back is asked for again: the frame is the one a fresh start draws";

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

std::set<GLuint> g_baking;           // The programs of the bake a test watches.
int              g_bakeDraws   = 0;  // Their draws and dispatches while a DrawHook looks.

void lookForBake() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    if (current > 0 && g_baking.count(static_cast<GLuint>(current)) > 0) ++g_bakeDraws;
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

struct ClosedRoom {
    EntityId ceiling;
    EntityId volume;
};

// Six fixed walls round a hollow of @p size, its floor polished, and in it a mirror ball, a volume and a probe, each to the middle of the walls.
ClosedRoom addClosedRoom(Scene& scene, ResourceManager& r, const glm::vec3& center, const glm::vec3& size) {
    constexpr float THICK = 0.4f;
    const Shapes shapes(r);
    const MaterialHandle white    = material(r, "test:plaster", glm::vec3(0.8f), 0.9f);
    const MaterialHandle polished = material(r, "test:polished", glm::vec3(0.8f), 0.1f);
    ClosedRoom room;
    for (int axis = 0; axis < 3; ++axis) {
        for (const float side : {-1.0f, 1.0f}) {
            glm::vec3 at    = center;
            glm::vec3 scale = size + 2.0f * THICK;
            at[axis]   += side * 0.5f * (size[axis] + THICK);
            scale[axis] = THICK;
            const bool isFloor  = axis == 1 && side < 0.0f;
            const EntityId wall = place(scene, shapes.cube, isFloor ? polished : white, at, scale);
            scene.get<Mesh>(wall).movable = false;
            if (axis == 1 && side > 0.0f) room.ceiling = wall;
        }
    }
    place(scene, shapes.sphere, material(r, "test:mirror", glm::vec3(0.95f), 0.05f, 1.0f), center - glm::vec3(0.0f, 0.5f, 0.0f));

    Transform filling;
    filling.position = center;
    room.volume      = scene.createEntity();
    scene.add(room.volume, filling);
    IrradianceVolume grid;
    grid.halfExtents   = 0.5f * size + 0.5f * THICK;
    grid.spacing       = 1.0f;
    grid.blendDistance = 0.25f * THICK;
    scene.add(room.volume, grid);
    const EntityId probe = scene.createEntity();
    scene.add(probe, filling);
    ReflectionProbe captured;
    captured.halfExtents = grid.halfExtents;
    scene.add(probe, captured);
    return room;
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

TEST("a room's light is baked again as its volume moves while textures no one sees, more than a frame sends up, are committed every frame") {
    constexpr uint32_t BAND_SIDE = 512;  // A texture of one band.
    static_assert(BAND_SIDE * BAND_SIDE * 4 == BAND_BYTES, "four channels of a byte");
    constexpr int MOST = 2000;
    Screen screen;
    ResourceManager& r = screen.resources();
    const Room room    = plainRoom(screen);
    std::vector<TextureHandle> written;
    bool begun = false;
    bool ended = false;
    int queued = 0;
    screen.play(MOST, [&](int frame) {
        if (frame == 1) {
            const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
            for (uint32_t i = 0; i < 2 * REGION_BANDS; ++i) {
                written.push_back(texture(r, "test:written" + std::to_string(i), BAND_SIDE, TextureUsage::Color, white));
            }
            screen.scene().get<Transform>(room.volume).position.x += 0.5f;
        } else {
            const bool rests = screen.gl().bakesRest();
            queued += screen.readiness().uploads > 0 ? 1 : 0;
            begun   = begun || !rests;
            ended   = begun && rests;
            if (ended) screen.finish();
        }
        for (const TextureHandle& each : written) r.commit(each);
    }, TICKS);
    CHECK(ended);
    CHECK(queued > 1);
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

TEST("a ball in a volume is lit alike wherever along a wall a lamp hangs, a spot's beam falls or a thin tube glows") {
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
    const EntityId eye = addEye(scene, {0.0f, 1.5f, -2.5f}, glm::vec3(0.0f));

    Light lamp;
    lamp.type      = LightType::Point;
    lamp.intensity = 20.0f;
    // It ends before the ball, so the wall alone lights the ball.
    lamp.radius  = 3.0f;
    lamp.shadows = LightShadows::None;
    Light beam = lamp;
    beam.type           = LightType::Spot;
    beam.intensity      = 1000.0f;
    beam.innerConeAngle = glm::radians(10.0f);
    beam.outerConeAngle = glm::radians(15.0f);
    Light dark = lamp;
    dark.intensity = 0.0f;
    struct Row {
        const char* what;
        Light       light;
        float       off;     ///< Meters off the wall.
        bool        isTube;  ///< Whether a glowing tube hangs there.
    };
    const Row rows[] = {
        {"a lamp close to the wall", lamp, 0.05f, false},
        {"a spot's narrow beam", beam, 1.0f, false},
        {"a glowing tube", dark, 0.05f, true},
    };

    constexpr int PLACES = 9;
    const EntityId light = addLamp(scene, glm::vec3(0.0f), glm::vec3(1.0f), 0.0f, 1.0f);
    MaterialAsset gas;
    gas.emission = glm::vec3(60.0f);
    const MaterialHandle glowing = r.add(std::move(gas), "test:gas");
    EntityId tube;
    std::vector<std::function<void()>> places;
    for (const Row& row : rows) {
        for (int i = 0; i < PLACES; ++i) {
            places.push_back([&, row, i] {
                const glm::vec3 at{0.08f * float(i) - 0.32f, 0.0f, row.off - 4.0f};
                scene.get<Light>(light)              = row.light;
                scene.get<Transform>(light).position = at;
                if (!row.isTube) return;
                // Made anew, as a fixed mesh that moves is found only after some frames.
                if (scene.isAlive(tube)) scene.destroyEntity(tube);
                tube = place(scene, shapes.cube, glowing, at, {0.1f, 2.0f, 0.1f});
                scene.get<Mesh>(tube).movable = false;
            });
        }
    }

    const Rect ball = Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10);
    const std::vector<Picture> frames = screen.shots(places);
    REQUIRE(frames.size() == places.size() + 1);
    auto frame = frames.begin() + 1;
    for (const Row& row : rows) {
        float least = 255.0f;
        float most  = 0.0f;
        std::printf("  %s:", row.what);
        for (int i = 0; i < PLACES; ++i, ++frame) {
            const float lit = luminance(frame->mean(ball));
            std::printf(" %.1f", lit);
            least = std::min(least, lit);
            most  = std::max(most, lit);
        }
        std::printf("\n");
        CHECK(least > 20.0f);
        CHECK(most < 1.1f * least);
    }
}

TEST("the sky's Intensity scales what the sky lights and nothing else: a closed room lit by a lamp stays as it is") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.drawAt(GraphicsPreset::Performance);
    const EntityId ceiling = addClosedRoom(scene, screen.resources(), glm::vec3(0.0f), {5.0f, 3.0f, 5.0f}).ceiling;
    addLamp(scene, {-1.5f, 0.8f, -1.5f}, glm::vec3(1.0f), 6.0f, 6.0f);
    // Along the floor to the foot of a wall, where a probe that faded out before it would show the sky.
    addEye(scene, {2.2f, -1.1f, -2.0f}, {-2.5f, -1.5f, -2.0f});

    float& intensity = scene.environment().sky.intensity;
    const std::vector<Picture> frames = screen.shots({
        [&] { intensity = 0.0f; },
        [&] { intensity = 3.0f; },
        [&] { scene.destroyEntity(ceiling); },
        [&] { intensity = 1.0f; },
    });
    REQUIRE(frames.size() == 5u);
    // Not checkSame(): the plaster in the probe's picture mirrors a trace of the sky, dimmed as the room is.
    CHECK(differing(frames[1], frames[0]) <= SAME_SHARE);
    CHECK(differing(frames[2], frames[0]) <= SAME_SHARE);
    CHECK(luminance(frames[3].mean()) > luminance(frames[4].mean()) + 10.0f);
}

TEST("a wall holds a lamp's light back in what a probe and a volume keep: a closed room beside a lamp stays dark") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.drawAt(GraphicsPreset::Performance);
    scene.environment().sky.intensity = 0.0f;
    const EntityId volume = addClosedRoom(scene, screen.resources(), glm::vec3(0.0f), {5.0f, 3.0f, 5.0f}).volume;
    const EntityId lamp = addLamp(scene, {4.5f, 0.0f, 0.0f}, glm::vec3(1.0f), 0.0f, 12.0f);
    scene.get<Transform>(lamp).rotation = glm::quatLookAt(glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId eye = addEye(scene, {2.0f, 0.3f, 2.0f}, {-0.3f, -0.5f, -0.3f});

    const auto shines = [&](LightType type, LightShadows shadows) {
        return [&scene, lamp, type, shadows] {
            Light& light = scene.get<Light>(lamp);
            light.type           = type;
            light.intensity      = 60.0f;
            light.innerConeAngle = glm::radians(30.0f);
            light.outerConeAngle = glm::radians(40.0f);
            light.shadows        = shadows;
        };
    };
    // One volume over the room and what is around it, the walls at other places between its probes with each @p shift.
    const auto reachesOut = [&](float shift) {
        return [&, shift] {
            shines(LightType::Point, LightShadows::Live)();
            scene.get<Transform>(volume).position = glm::vec3(shift);
            IrradianceVolume& grid = scene.get<IrradianceVolume>(volume);
            grid.halfExtents = {7.0f, 5.0f, 7.0f};
            grid.spacing     = 2.0f;
        };
    };
    const std::vector<Picture> frames = screen.shots({
        shines(LightType::Point, LightShadows::Live),
        shines(LightType::Spot, LightShadows::Live),
        shines(LightType::Point, LightShadows::None),
        reachesOut(0.0f),
        // Probes on the inner faces of the walls, two centimeters before them, and inside them.
        reachesOut(0.5f),
        reachesOut(0.48f),
        reachesOut(0.7f),
        // The wall before the lamp, with several samples a pixel: one at a seam is shaded at its middle, which can lie behind the wall.
        [&] {
            reachesOut(0.0f)();
            scene.get<Transform>(volume).position.x = 0.6f;
            scene.get<IrradianceVolume>(volume).halfExtents = {7.0f, 1.5f, 2.5f};
            screen.drawAt(GraphicsPreset::Max);
            scene.get<Transform>(eye).position = {-1.5f, -1.2f, 0.4f};
            scene.get<Transform>(eye).rotation = glm::quatLookAt(glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        },
    });
    REQUIRE(frames.size() == 9u);
    for (const size_t dark : {1, 2, 4, 5, 6, 7}) checkSame(frames[dark], frames[0]);
    CHECK(luminance(frames[3].mean()) > luminance(frames[0].mean()) + 10.0f);
    float brightest = 0.0f;
    for (uint32_t y = 0; y < frames.back().height; ++y) {
        for (uint32_t x = 0; x < frames.back().width; ++x) brightest = std::max(brightest, luminance(frames.back().at(x, y)));
    }
    std::printf("  the brightest pixel of the wall before the lamp: %.1f\n", brightest);
    CHECK(brightest < 4.0f);
}

namespace {

// The most that a frame's light changes from a pixel to the next, in levels, between the pixels that show @p least and @p most.
float steepest(
    const Picture& frame,
    Scene& scene,
    EntityId eye,
    const glm::vec3& least,
    const glm::vec3& most
) {
    const glm::uvec2 from(pixelOf(scene, eye, least));
    const glm::uvec2 to(pixelOf(scene, eye, most));
    float levels = 0.0f;
    for (uint32_t y = from.y; y < to.y; ++y) {
        for (uint32_t x = from.x; x < to.x; ++x) {
            const float here = luminance(frame.at(x, y));
            levels = std::max({levels, std::abs(luminance(frame.at(x + 1, y)) - here), std::abs(luminance(frame.at(x, y + 1)) - here)});
        }
    }
    return levels;
}

} // namespace

TEST("a volume's light has no edge of its own on a floor: beside the end of a wall it changes as smoothly as in the open") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    screen.drawAt(GraphicsPreset::Performance);
    scene.environment().sky.intensity = 0.0f;
    const Shapes shapes(r);
    const MaterialHandle white = material(r, "test:plaster", glm::vec3(0.8f), 0.9f);
    MaterialAsset glow;
    glow.emission = glm::vec3(8.0f);
    const auto fixed = [&](const MaterialHandle& look, const glm::vec3& at, const glm::vec3& scale) {
        const EntityId id = place(scene, shapes.cube, look, at, scale);
        scene.get<Mesh>(id).movable = false;
    };
    fixed(white, {0.0f, -0.2f, 0.0f}, {16.0f, 0.4f, 16.0f});
    // The wall runs from the left to the middle of the picture, and all light comes from a panel behind it.
    fixed(white, {-4.0f, 1.5f, 0.0f}, {8.0f, 3.0f, 0.3f});
    fixed(r.add(std::move(glow), "test:panel"), {-4.0f, 1.5f, -6.0f}, {4.0f, 2.0f, 0.1f});

    Transform middle;
    middle.position = {0.0f, 2.0f, 0.0f};
    const EntityId volume = scene.createEntity();
    scene.add(volume, middle);
    IrradianceVolume grid;
    grid.halfExtents   = {8.0f, 2.5f, 8.0f};
    grid.spacing       = 2.0f;
    grid.blendDistance = 0.1f;
    scene.add(volume, grid);
    const EntityId eye = addEye(scene, {0.8f, 4.0f, 0.02f}, {0.8f, 0.0f, 0.0f});

    // The probes at several places beside the wall's end, which lies at the origin.
    constexpr float SHIFTS[] = {-0.6f, -0.2f, 0.2f, 0.6f};
    std::vector<std::function<void()>> places;
    for (const float shift : SHIFTS) places.push_back([&, shift] { scene.get<Transform>(volume).position.x = shift; });
    const std::vector<Picture> frames = screen.shots(places);
    REQUIRE(frames.size() == std::size(SHIFTS) + 1);
    for (size_t i = 1; i < frames.size(); ++i) {
        const float past   = steepest(frames[i], scene, eye, {0.1f, 0.0f, -0.8f}, {1.6f, 0.0f, 0.8f});
        const float behind = steepest(frames[i], scene, eye, {-1.0f, 0.0f, 0.5f}, {0.1f, 0.0f, 1.4f});
        std::printf("  the probes moved by %.1f: %.1f levels from a pixel to the next past the wall's end, %.1f behind the wall\n", SHIFTS[i - 1], past, behind);
        // Light and dark meet at the end itself: over 25 it is a step.
        CHECK(past < 25.0f);
        CHECK(behind < 10.0f);
    }
}

TEST("the daylight around a house stays off the walls beside its window and its door, and off a board that faces a wall") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    screen.drawAt(GraphicsPreset::Performance);
    const Shapes shapes(r);
    const MaterialHandle white = material(r, "test:plaster", glm::vec3(0.8f), 0.9f);
    const auto fixed = [&](const glm::vec3& at, const glm::vec3& scale) {
        const EntityId id = place(scene, shapes.cube, white, at, scale);
        scene.get<Mesh>(id).movable = false;
        return id;
    };
    fixed({0.0f, -0.1f, 0.0f}, {40.0f, 0.2f, 40.0f});
    fixed({0.0f, 3.1f, 0.0f}, {6.4f, 0.2f, 6.4f});
    for (const float side : {-3.1f, 3.1f}) fixed({side, 1.5f, 0.0f}, {0.2f, 3.0f, 6.4f});
    fixed({0.0f, 1.5f, 3.1f}, {6.0f, 3.0f, 0.2f});
    // A window of a meter in the wall before the eye, and a door once the piece under it is gone.
    for (const float side : {-1.75f, 1.75f}) fixed({side, 1.5f, -3.1f}, {2.5f, 3.0f, 0.2f});
    fixed({0.0f, 2.5f, -3.1f}, {1.0f, 1.0f, 0.2f});
    const EntityId sill = fixed({0.0f, 0.5f, -3.1f}, {1.0f, 1.0f, 0.2f});
    // A board that half faces the side wall, nearer to it than a surface reads the volume off itself.
    const EntityId board = fixed({2.7f, 0.9f, -1.0f}, {0.5f, 1.0f, 0.1f});
    scene.get<Transform>(board).rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    Transform middle;
    middle.position = {0.0f, 2.0f, 0.0f};
    const EntityId volume = scene.createEntity();
    scene.add(volume, middle);
    IrradianceVolume grid;
    grid.halfExtents   = {12.0f, 2.5f, 12.0f};
    grid.spacing       = 2.5f;
    grid.blendDistance = 0.1f;
    scene.add(volume, grid);
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 2.8f}, {0.0f, 1.6f, -3.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Transform>(volume).position = {0.5f, 2.0f, 0.6f}; },
        [&] { scene.destroyEntity(sill); },
    });
    REQUIRE(frames.size() == 3u);
    const glm::vec2 opening[] = {pixelOf(scene, eye, {-0.5f, 2.0f, -3.0f}), pixelOf(scene, eye, {0.5f, 0.0f, -3.0f})};
    for (const Picture& frame : frames) {
        const float sky = luminance(frame.mean(Rect::around(pixelOf(scene, eye, {0.0f, 1.8f, -3.0f}), 4)));
        // Through the door light falls on the floor.
        const uint32_t rows = &frame == &frames.back() ? static_cast<uint32_t>(opening[1].y) : frame.height;
        float beside = 0.0f;
        for (uint32_t y = 0; y < rows; ++y) {
            for (uint32_t x = 0; x < frame.width; ++x) {
                const bool isOpen = x + 3 > opening[0].x && x < opening[1].x + 3 && y + 3 > opening[0].y && y < opening[1].y;
                if (!isOpen) beside = std::max(beside, luminance(frame.at(x, y)));
            }
        }
        std::printf("  the sky in the opening %.1f, the brightest beside it %.1f\n", sky, beside);
        CHECK(sky > 60.0f);
        CHECK(beside < 0.25f * sky);
    }
}

TEST("a polished floor in a room mirrors a doorway to the sky as that sky, where the picture shows it") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Room room = bakedRoom(scene, r);
    const EntityId floor = place(
        scene,
        Shapes(r).cube,
        material(r, "test:steel", glm::vec3(0.95f), 0.02f, 1.0f),
        {0.0f, 0.005f, 0.0f},
        {7.9f, 0.01f, 7.9f}
    );
    scene.get<Mesh>(floor).movable = false;
    // Without a probe's picture the room dims the sky in its floor, as the volume says how dark it is.
    scene.destroyEntity(room.probe);
    const glm::vec3 from(0.0f, 1.7f, -3.0f);
    Transform& eye = scene.get<Transform>(room.eye);
    eye.position = from;
    eye.rotation = glm::quatLookAt(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    // A ray that leaves the eye that steeply down meets the floor before the doorway, and leaves it through that as steeply up.
    constexpr float STEEP = 0.27f;
    const glm::vec2 mirrored = pixelOf(scene, room.eye, {0.0f, 0.01f, from.z + (from.y - 0.01f) / STEEP});
    const glm::vec2 seen     = pixelOf(scene, room.eye, from + 100.0f * glm::vec3(0.0f, STEEP, 1.0f));
    const Picture frame = screen.shot();
    const float sky     = luminance(frame.mean(Rect::around(seen, 4)));
    const float inFloor = luminance(frame.mean(Rect::around(mirrored, 4)));
    // The mirrored doorway and window whole, most of whose sky the wall over them hides from the eye.
    const float inDoorway = steepest(frame, scene, room.eye, {0.45f, 0.01f, 3.6f}, {-0.15f, 0.01f, -0.5f});
    const float inWindow  = steepest(frame, scene, room.eye, {3.7f, 0.01f, 0.4f}, {2.45f, 0.01f, -0.5f});
    std::printf("  the sky %.1f, in the floor %.1f; from a pixel to the next at most %.1f levels in the mirrored doorway, %.1f in the window\n", sky, inFloor, inDoorway, inWindow);
    CHECK(sky > 60.0f);
    CHECK(std::abs(inFloor - sky) < 0.15f * sky);
    CHECK(inDoorway < 10.0f);
    CHECK(inWindow < 10.0f);
}

TEST("a probe and a volume picture what never moves, and leave out what may") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    screen.drawAt(GraphicsPreset::Performance);
    addClosedRoom(scene, r, glm::vec3(0.0f), {5.0f, 3.0f, 5.0f});
    MaterialAsset glow;
    glow.albedo   = {0.0f, 0.0f, 0.0f, 1.0f};
    glow.emission = {0.0f, 6.0f, 0.0f};
    // Behind the eye, so only the probe and the volume bring its light into view.
    const EntityId panel = place(
        scene,
        Shapes(r).cube,
        r.add(std::move(glow), "test:panel"),
        {0.0f, 0.0f, 2.3f},
        {3.0f, 2.0f, 0.1f}
    );
    addEye(scene, {0.0f, 0.3f, 1.8f}, {0.0f, -0.4f, -1.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Mesh>(panel).movable = false; },
        [&] { scene.destroyEntity(panel); },
    });
    REQUIRE(frames.size() == 3u);
    checkSame(frames[0], frames[2]);
    CHECK(frames[1].mean().y > frames[2].mean().y + 20.0f);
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
