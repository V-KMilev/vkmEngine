// Bakes follow what they are made from: a world changed in play draws as one that was so from its start, with no Rebake asked. Drawn at the lowest quality, where no screen-space reflection hides a stale probe.

#include <cstddef>
#include <cstdio>
#include <functional>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "convention/gl_depth.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "io/asset/engine_assets.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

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

// Raises a fixed block between the sun and the room's window, outside all that the room's captures read.
EntityId raiseTower(Screen& screen) {
    Scene& scene = screen.scene();
    const glm::vec3 window(4.2f, 1.4f, 0.25f);
    const glm::vec3 at = window + 60.0f * scene.environment().sunDirection();
    const MaterialHandle look = material(screen.resources(), "test:tower", glm::vec3(0.5f));
    const EntityId tower = place(scene, Shapes(screen.resources()).cube, look, at, glm::vec3(6.0f));
    scene.get<Mesh>(tower).movable = false;
    return tower;
}

// A fixed block close to the lamp and large in the probes' view, so that its color is in every wall beside it.
EntityId addBlock(Screen& screen, const glm::vec3& albedo) {
    const MaterialHandle look = material(screen.resources(), "test:block_look", albedo);
    const EntityId block = place(screen.scene(), Shapes(screen.resources()).cube, look, {-1.8f, 1.5f, -1.8f}, glm::vec3(1.6f));
    screen.scene().get<Mesh>(block).movable = false;
    return block;
}

// Hangs a lamp far outside the room's window, and a small fixed board close before it, outside all that the room's captures read.
EntityId boardLamp(Screen& screen) {
    Scene& scene = screen.scene();
    const EntityId lamp = addLamp(scene, {12.0f, 1.6f, 0.25f}, {0.4f, 1.0f, 0.4f}, 300.0f, 20.0f);
    scene.get<Light>(lamp).shadows = LightShadows::Live;
    const MaterialHandle look = material(screen.resources(), "test:board", glm::vec3(0.5f));
    const EntityId board = place(
        scene,
        Shapes(screen.resources()).cube,
        look,
        {11.4f, 1.6f, 0.25f},
        {0.1f, 0.7f, 0.7f}
    );
    scene.get<Mesh>(board).movable = false;
    return board;
}

struct Step {
    const char*                  what;
    std::function<void(Screen&)> make;
};

// Makes the first @p atStart of @p steps before a frame runs, and the rest in play, each once the bakes rest. Returns a frame of the world with its bakes at rest, then one after each step made in play.
std::vector<Picture> played(const std::vector<Step>& steps, size_t atStart) {
    constexpr int RESTING = 3000;  // The most frames that the bakes are given to rest; it only stops a hang.
    Screen screen;
    const FarDepths depths;
    size_t made = 0;
    while (made < atStart) steps[made++].make(screen);
    std::vector<Picture> shown;
    int changed = 0;      // The frame that the last step was made after.
    bool rested = false;  // Whether the bakes rested in the last frame, so this one draws what they made.
    screen.hurry(true);
    screen.play(static_cast<int>(steps.size() + 1) * RESTING, [&](int frame) {
        if (!rested) {
            rested = frame > changed && frame >= UNDER_WAY && screen.gl().bakesRest();
            return;
        }
        shown.push_back(screen.picture());
        if (made == steps.size()) return screen.finish();
        steps[made++].make(screen);
        changed = frame;
        rested  = false;
    }, 16);
    return shown;
}

// Checks that @p shown, the frame after @p step, is @p fresh. Stale indirect light moves every pixel by a level or less, so the mean is held too.
void drawsAs(const Step& step, const Picture& shown, const Picture& fresh) {
    const float apart = differing(shown, fresh);
    const float mean  = meanApart(shown, fresh);
    std::printf("  %s: %.4f of the frame apart, %.3f levels on average\n", step.what, apart, mean);
    CHECK(apart <= SAME_SHARE);
    CHECK(mean < 0.2f);
}

// Checks that the first of @p steps, changed in play by each of the others in turn, draws after each as a world that was so from its start.
void drawsAsMadeSo(const std::vector<Step>& steps) {
    const std::vector<Picture> shown = played(steps, 1);
    REQUIRE(shown.size() == steps.size());
    for (size_t made = 1; made < steps.size(); ++made) {
        const std::vector<Step> sofar(steps.begin(), steps.begin() + static_cast<std::ptrdiff_t>(made) + 1);
        const std::vector<Picture> fresh = played(sofar, sofar.size());
        REQUIRE(fresh.size() == 1u);
        drawsAs(steps[made], shown[made], fresh[0]);
    }
}

} // namespace

TEST("a baked room changed in play draws as one that was so from the start") {
    EntityId block;
    EntityId tower;
    EntityId board;
    drawsAsMadeSo({
        {"the room", [&](Screen& screen) {
            plainRoom(screen);
            block = addBlock(screen, {0.9f, 0.03f, 0.03f});
            tower = raiseTower(screen);
            board = boardLamp(screen);
        }},
        {"a fixed block goes", [&](Screen& screen) { screen.scene().destroyEntity(block); }},
        {"a tower far outside the room, between its window and the sun, goes", [&](Screen& screen) { screen.scene().destroyEntity(tower); }},
        {"a board far outside the room, between its window and a lamp, goes", [&](Screen& screen) { screen.scene().destroyEntity(board); }},
        {"a fixed wall is built", [](Screen& screen) { buildWall(screen.scene(), screen.resources()); }},
        {"the sun moves", [](Screen& screen) { screen.scene().environment().sky.sunElevation = 20.0f; }},
    });
}

TEST("a fixed block given a color in an editor lights its room as one whose material has that color") {
    const glm::vec3 pale(0.9f);
    const glm::vec3 red(1.0f, 0.03f, 0.03f);
    EntityId block;
    const auto roomWith = [&](const glm::vec3& albedo) {
        return Step{"the room", [&block, albedo](Screen& screen) {
            plainRoom(screen);
            block = addBlock(screen, albedo);
            // An editor's cull looks at each fixed mesh in every frame, a game's at one in many.
            screen.chrome().authoring = true;
        }};
    };
    const Step paint{"the block is painted", [&](Screen& screen) { screen.scene().get<Mesh>(block).color = red; }};
    const std::vector<Picture> shown = played({roomWith(pale), paint}, 1);
    const std::vector<Picture> made  = played({roomWith(pale * red)}, 1);
    REQUIRE(shown.size() == 2u);
    REQUIRE(made.size() == 1u);
    CHECK(meanApart(shown[0], made[0]) > 0.2f);
    drawsAs(paint, shown[1], made[0]);
}

TEST("a tower far outside a room's region, between its window and the sun, goes in play: once the room's probe, in no volume, has followed, the frame is the one a fresh start without it draws") {
    EntityId tower;
    drawsAsMadeSo({
        {"the room", [&](Screen& screen) {
            screen.scene().destroyEntity(plainRoom(screen).volume);
            tower = raiseTower(screen);
        }},
        {"the tower goes", [&](Screen& screen) { screen.scene().destroyEntity(tower); }},
    });
}

TEST("bakes that end in one frame rest only once the probes have followed the volume's new light") {
    constexpr int MOST = 400;  // Frames; it only stops a hang.
    Screen screen;
    plainRoom(screen);
    const EntityId tower = raiseTower(screen);
    screen.hurry(true, 60.0f);
    int gone    = 0;      // The frame that the tower went after.
    bool rested = false;  // Whether the bakes rested in the last frame.
    screen.play(MOST, [&](int frame) {
        const bool rests = frame >= UNDER_WAY && frame > gone && screen.gl().bakesRest();
        if (rested) {
            CHECK(rests);
            return screen.finish();
        }
        if (!rests) return;
        rested = gone > 0;
        if (gone > 0) return;
        screen.scene().destroyEntity(tower);
        gone = frame;
    }, 16);
    CHECK(rested);
}

TEST("a probe added after the lightmaps baked takes the sky its own center sees: under an overhang in its box the frame is the one a fresh start draws") {
    drawsAsMadeSo({
        {"the shed", [](Screen& screen) {
            screen.drawAt(GraphicsPreset::Performance);
            shed(screen.scene(), screen.resources());
        }},
        {"a probe is added", [](Screen& screen) { addOpenProbe(screen.scene()); }},
    });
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
        const MeshHandle slab  = levels ? leveledCube(r, speck, 0.0f) : shapes.cube;

        // Behind the eye: the ball shows it only as the probe captured it.
        const std::vector<Picture> frames = screen.shots({[&] {
            const MaterialHandle red = material(r, "test:built", {0.9f, 0.05f, 0.05f}, 0.8f);
            const EntityId wall = place(scene, slab, red, {0.0f, 2.0f, 9.0f}, {12.0f, 4.0f, 0.4f});
            scene.get<Mesh>(wall).movable = false;
        }}, UNDER_WAY);
        REQUIRE(frames.size() == 2u);

        const Rect ball = Rect::around(pixelOf(scene, eye, at), 10);
        const auto redder = [&](const Picture& frame) { return frame.mean(ball).x - frame.mean(ball).z; };
        std::printf("  the ball's red past its blue by %.1f, then by %.1f\n", redder(frames[0]), redder(frames[1]));
        CHECK(redder(frames[1]) > redder(frames[0]) + 10.0f);
    }
}
