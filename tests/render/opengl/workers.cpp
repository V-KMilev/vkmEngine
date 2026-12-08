// The backend sorts the opaque draws' keys and the particles on the pool. These tests check that it draws the same frames with workers as without.

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"
#include "ecs/component/scene/transform.h"

#include "harness/check.h"
#include "harness/workers.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

constexpr int CROWD_SIDE  = 24;  ///< Cubes along each side of the crowd's square: enough that the keys' loop is shared.
constexpr int CROWD_LOOKS = 6;   ///< Materials, so that the keys differ.
constexpr int SMOKES      = 6;   ///< Alpha emitters close together, whose cards cross, so that their order shows.
constexpr int FRAMES      = 8;

// A crowd of cubes in a few materials, all in view.
void layCubes(Screen& screen) {
    Scene& scene = screen.scene();
    ResourceManager& resources = screen.resources();
    const Shapes shapes(resources);
    addFloor(scene, shapes, material(resources, "test:floor", {0.4f, 0.4f, 0.4f}));
    addSun(scene);
    addEye(scene, {0.0f, 6.0f, 18.0f}, {0.0f, 1.0f, 0.0f});

    std::vector<MaterialHandle> looks;
    for (int m = 0; m < CROWD_LOOKS; ++m) {
        const float t = static_cast<float>(m) / static_cast<float>(CROWD_LOOKS);
        looks.push_back(material(resources, "test:paint" + std::to_string(m), {t, 1.0f - t, 0.5f}));
    }
    for (int c = 0; c < CROWD_SIDE * CROWD_SIDE; ++c) {
        const float column = static_cast<float>(c % CROWD_SIDE - CROWD_SIDE / 2);
        const float row    = static_cast<float>(c / CROWD_SIDE);
        const MaterialHandle look = looks[static_cast<size_t>(c % CROWD_LOOKS)];
        place(scene, shapes.cube, look, {0.6f * column, 0.2f, -0.6f * row}, glm::vec3(0.4f));
    }
}

// Smoke of several colors with sparks through it, before the cubes.
void addSmoke(Scene& scene) {
    for (int s = 0; s < 2 * SMOKES; ++s) {
        const bool smoke  = s < SMOKES;
        const float t     = static_cast<float>(s % SMOKES) / static_cast<float>(SMOKES);
        const EntityId id = scene.createEntity();
        Transform at;
        at.position = {1.2f * static_cast<float>(s % SMOKES) - 3.0f, 0.5f, 4.0f};
        scene.add(id, at);
        ParticleEmitter emitter;
        emitter.rate       = 200.0f;
        emitter.lifetime   = {1.5f, 2.5f};
        emitter.size       = smoke ? Math::FloatRange{0.6f, 1.0f} : Math::FloatRange{0.05f, 0.1f};
        emitter.blend      = smoke ? ParticleBlend::Alpha : ParticleBlend::Additive;
        emitter.color.keys = {{0.0f, {t, 0.3f, 1.0f - t, smoke ? 0.6f : 1.0f}}, {1.0f, {t, 0.3f, 1.0f - t, 0.0f}}};
        scene.add(id, emitter);
    }
}

// Each frame's picture, and how many draws made it.
struct Run {
    std::vector<Picture> frames;
    std::vector<int>     draws;
};

int s_draws = 0;

void countDraw() {
    ++s_draws;
}

Run playCrowd(bool held) {
    Screen screen;
    layCubes(screen);
    addSmoke(screen.scene());
    // Once the screen has loaded GL.
    const DrawHook hook(countDraw);
    // Released before the screen, because the screen's destructor waits for the pool's work.
    std::optional<HeldWorkers> workers;
    Run run;
    // Held from the first frame of play, because loading the world runs on the pool too.
    screen.play(FRAMES + 1, [&](int frame) {
        if (frame > 1) {
            run.frames.push_back(screen.picture());
            run.draws.push_back(s_draws);
        } else if (held) {
            workers.emplace();
        }
        s_draws = 0;
    });
    return run;
}

int s_queued = 0;

// With every worker held, what is queued stays so until this runs it.
void countQueued() {
    while (runQueued()) ++s_queued;
}

// How many pieces of work one frame leaves to the pool while it draws.
int queuedByAFrame(bool smoke) {
    Screen screen;
    layCubes(screen);
    // No shadow, whose casters are culled on the pool.
    screen.scene().forEach<Light>([](EntityId, Light& light) { light.shadows = LightShadows::None; });
    if (smoke) addSmoke(screen.scene());
    const DrawHook hook(countQueued);
    std::optional<HeldWorkers> workers;
    screen.play(2, [&](int frame) {
        if (frame > 1) return;
        workers.emplace();
        s_queued = 0;
    });
    return s_queued;
}

// Compares each frame drawn with workers against the same frame drawn without them.
void checkCrowdAtThisPool() {
    const Run alone = playCrowd(true);
    REQUIRE(alone.frames.size() == static_cast<size_t>(FRAMES));
    const Run shared = playCrowd(false);
    REQUIRE(shared.frames.size() == alone.frames.size());
    CHECK(shared.draws == alone.draws);
    for (size_t f = 0; f < alone.frames.size(); ++f) {
        const float apart = differing(shared.frames[f], alone.frames[f]);
        std::printf("  frame %zu: %.4f of its pixels apart\n", f + 1, static_cast<double>(apart));
        CHECK(apart <= SAME_SHARE);
    }
}

} // namespace

TEST("a frame draws the same with one worker as with none") {
    startPool(1);
    checkCrowdAtThisPool();
}

TEST("a frame draws the same with every worker as with none") {
    startPool(std::max<size_t>(2, logicalCpuCount() - 1));
    checkCrowdAtThisPool();
}

TEST("a frame wakes the pool for its particles, and for nothing when it has none") {
    startPool(1);
    CHECK(queuedByAFrame(true) > 0);
    CHECK(queuedByAFrame(false) == 0);
}
