// Bakes follow what they are made from: a fixed mesh built or removed in play, or a probe added after the lightmaps baked, draws as a fresh start of that world does, with no Rebake asked. Drawn at the lowest quality, where no screen-space reflection hides a stale probe.

#include <cstdio>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "convention/gl_depth.h"
#include "ecs/component/render/lod.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr const char* BUILT_AROUND =
    "a fixed wall built in a baked room in play: once the volume, the probe and the lightmaps have followed it, the frame is the one a fresh start draws";

constexpr const char* GONE = "a volume baked again once a fixed block in it is gone is lit as one baked without it";

constexpr const char* PROBE_ADDED =
    "a probe added after the lightmaps baked takes the sky its own center sees: under an overhang in its box the frame is the one a fresh start draws";

void buildWall(Scene& scene, ResourceManager& r) {
    const MeshHandle block = r.add(engineShape(EngineShapes::CUBE), "test:built");
    const MaterialHandle red = material(r, "test:red", {0.9f, 0.1f, 0.1f}, 0.8f);
    const EntityId wall = place(scene, block, red, {-3.6f, 1.5f, 1.0f}, {0.6f, 3.0f, 3.0f});
    scene.get<Mesh>(wall).movable = false;
}

void shed(Scene& scene, ResourceManager& r) {
    const MeshHandle block     = r.add(engineShape(EngineShapes::CUBE), "test:shed");
    const MaterialHandle stone = material(r, "test:stone", {0.7f, 0.7f, 0.68f}, 0.9f);
    const auto fixed = [&](glm::vec3 at, glm::vec3 scale) {
        scene.get<Mesh>(place(scene, block, stone, at, scale)).movable = false;
    };
    fixed({0.0f, -0.2f, 0.0f}, {16.0f, 0.4f, 16.0f});
    fixed({-4.0f, 2.6f, 0.0f}, {8.0f, 0.4f, 8.0f});
    fixed({-8.2f, 1.2f, 0.0f}, {0.4f, 2.4f, 8.0f});
    scene.environment().sky.sunAzimuth   = 100.0f;
    scene.environment().sky.sunElevation = 40.0f;
    scene.get<Light>(addSun(scene)).shadows = LightShadows::Baked;
    addEye(scene, {4.0f, 1.6f, 5.0f}, {-3.0f, 0.2f, -1.0f});
}

void addOpenProbe(Scene& scene) {
    const EntityId probe = scene.createEntity();
    Transform at;
    at.position = {3.0f, 1.5f, 0.0f};
    scene.add(probe, at);
    ReflectionProbe captured;
    captured.halfExtents = {8.0f, 2.0f, 6.0f};
    scene.add(probe, captured);
}

// Clears each eye depth made while it lives to the far plane, so all a bake can find in it is what the bake before left.
class FarDepths {
    public:
        FarDepths() { s_storage = std::exchange(glad_glTextureStorage2D, storage); }
        ~FarDepths() { glad_glTextureStorage2D = s_storage; }

        FarDepths(const FarDepths& other) = delete;
        FarDepths& operator=(const FarDepths& other) = delete;

        FarDepths(FarDepths && other) = delete;
        FarDepths& operator=(FarDepths && other) = delete;

    private:
        static void GLAPIENTRY storage(GLuint name, GLsizei levels, GLenum format, GLsizei width, GLsizei height) {
            s_storage(name, levels, format, width, height);
            if (format == GLDepth::EYE_FORMAT) glClearTexImage(name, 0, GL_DEPTH_COMPONENT, GL_FLOAT, &GLDepth::EYE_CLEAR);
        }

    private:
        inline static PFNGLTEXTURESTORAGE2DPROC s_storage = nullptr;
};

} // namespace

TEST(BUILT_AROUND) {
    Screen screen;
    Scene& scene = screen.scene();
    plainRoom(screen);
    if (isFreshStart()) {
        buildWall(scene, screen.resources());
        keepFreshStart(screen.shot());
        return;
    }

    // Until each bake has settled on the new world and traded its product in, the frames show the room as baked before.
    const std::vector<Picture> frames = screen.shots({[&] { buildWall(scene, screen.resources()); }}, UNDER_WAY);
    REQUIRE(frames.size() == 2u);

    const Picture fresh = freshStart(BUILT_AROUND);
    REQUIRE(fresh.width == WIDTH);
    const float apart = differing(frames[1], fresh);
    const float mean  = meanApart(frames[1], fresh);
    std::printf("  %.4f of the frame apart from a fresh start's, %.3f levels on average\n", apart, mean);
    CHECK(apart < 0.002f);
    CHECK(mean < 0.2f);
}

TEST(GONE) {
    Screen screen;
    const FarDepths depths;
    plainRoom(screen);
    if (isFreshStart()) {
        keepFreshStart(screen.shot());
        return;
    }
    // Close to the lamp and large in the probes' view, so its red is in every wall beside it.
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle red = material(screen.resources(), "test:red", {0.9f, 0.03f, 0.03f});
    const EntityId block     = place(scene, shapes.cube, red, {-1.8f, 1.5f, -1.8f}, glm::vec3(1.6f));
    scene.get<Mesh>(block).movable = false;
    const std::vector<Picture> shown = screen.shots({[&] { scene.destroyEntity(block); }});
    REQUIRE(shown.size() == 2u);
    const Picture fresh = freshStart(GONE);
    REQUIRE(fresh.width == shown[1].width);
    const float apart = differing(shown[1], fresh);
    const float mean  = meanApart(shown[1], fresh);
    std::printf("  %.4f of the frame apart from a fresh start's, %.3f levels on average\n", apart, mean);
    CHECK(apart < 0.002f);
    CHECK(mean < 0.2f);
}

TEST(PROBE_ADDED) {
    Screen screen;
    screen.drawAt(GraphicsPreset::Performance);
    Scene& scene = screen.scene();
    shed(scene, screen.resources());
    if (isFreshStart()) {
        addOpenProbe(scene);
        keepFreshStart(screen.shot());
        return;
    }

    // Added once the lightmaps are baked: its capture, and the sky its center sees, come after them.
    const std::vector<Picture> frames = screen.shots({[&] { addOpenProbe(scene); }}, UNDER_WAY);
    REQUIRE(frames.size() == 2u);

    const Picture fresh = freshStart(PROBE_ADDED);
    REQUIRE(fresh.width == WIDTH);
    const float apart = differing(frames[1], fresh);
    const float mean  = meanApart(frames[1], fresh);
    std::printf("  %.4f of the frame apart from a fresh start's, %.3f levels on average\n", apart, mean);
    CHECK(apart < 0.002f);
    CHECK(mean < 0.2f);
}

TEST("a fixed wall built in a probe's region, with no volume to light it anew, is in what the probe shows, as it was given and not at the level the eye draws it at") {
    for (const bool levels : {false, true}) {
        Screen screen;
        screen.drawAt(GraphicsPreset::Performance);
        Scene& scene = screen.scene();
        ResourceManager& r = screen.resources();
        const EntityId eye = yard(scene, r).eye;
        const Shapes shapes(r);
        const glm::vec3 at(0.0f, 0.8f, 2.0f);
        place(scene, shapes.sphere, material(r, "test:chrome", glm::vec3(0.95f), 0.05f, 1.0f), at);
        const EntityId probe = scene.createEntity();
        Transform middle;
        middle.position = {0.0f, 2.0f, 3.0f};
        scene.add(probe, middle);
        ReflectionProbe captured;
        captured.halfExtents = {8.0f, 2.0f, 8.0f};
        scene.add(probe, captured);
        // A level too small to see.
        MeshAsset small = engineShape(EngineShapes::CUBE);
        for (auto& vertex : small.vertices) vertex.position *= 0.001f;
        small.computeAndSetBounds();
        const MeshHandle speck = r.add(std::move(small), "test:speck");

        // Behind the eye: the ball shows it only as the probe captured it.
        const std::vector<Picture> frames = screen.shots({[&] {
            const MaterialHandle red = material(r, "test:built", {0.9f, 0.05f, 0.05f}, 0.8f);
            const EntityId wall = place(scene, shapes.cube, red, {0.0f, 2.0f, 9.0f}, {12.0f, 4.0f, 0.4f});
            scene.get<Mesh>(wall).movable = false;
            if (!levels) return;
            LOD lod;
            lod.levels.push_back({AssetRef<MeshAsset>(speck), 0.5f});
            scene.add(wall, lod);
        }}, UNDER_WAY);
        REQUIRE(frames.size() == 2u);

        const Rect ball = Rect::around(pixelOf(scene, eye, at), 10);
        const auto redder = [&](const Picture& frame) { return frame.mean(ball).x - frame.mean(ball).z; };
        std::printf("  the ball's red past its blue by %.1f, then by %.1f\n", redder(frames[0]), redder(frames[1]));
        CHECK(redder(frames[1]) > redder(frames[0]) + 10.0f);
    }
}
