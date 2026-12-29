// The backend's parts that a picture would not single out.

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/buffer/timer_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_spent_textures.h"
#include "gl_backend.h"
#include "gl_shader_constants.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_probe_manager.h"
#include "storage/light/gl_irradiance_volume.h"
#include "storage/light/gl_shadow_atlas.h"
#include "core/frame/frame_times.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/render/outline.h"
#include "ecs/component/scene/transform.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "harness/watch.h"
#include "render/opengl/arrival.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/live_textures.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

class TextureNames {
    public:
        TextureNames() { s_label = std::exchange(glad_glObjectLabel, label); }
        ~TextureNames() {
            glad_glObjectLabel = s_label;
            s_names.clear();
        }

        TextureNames(const TextureNames& other) = delete;
        TextureNames& operator=(const TextureNames& other) = delete;

        TextureNames(TextureNames && other) = delete;
        TextureNames& operator=(TextureNames && other) = delete;

    public:
        std::vector<std::string> next() { return std::exchange(s_names, {}); }

    private:
        static void GLAPIENTRY label(GLenum kind, GLuint name, GLsizei length, const GLchar* text) {
            if (kind == GL_TEXTURE && text) s_names.push_back(length < 0 ? std::string(text) : std::string(text, static_cast<size_t>(length)));
            s_label(kind, name, length, text);
        }

    private:
        inline static PFNGLOBJECTLABELPROC     s_label = nullptr;
        inline static std::vector<std::string> s_names;
};

constexpr int MOST = 3000;  ///< The most frames a world is given to bake what a test changes, or to rest; a test ends once it has.

// What each of 30 frames that @p screen draws allocates, once it has drawn @p settled and rests. Until then it frees textures, and a software driver compiles anew, in this process, a program that sampled one.
std::vector<uint64_t> allocationsAtRest(Screen& screen, int settled = 0) {
    constexpr size_t WATCHED = 30;
    std::vector<uint64_t> frames;
    frames.reserve(WATCHED);  // Ahead, or its own growth would count.
    uint64_t last = 0;
    bool rested   = false;
    screen.play(MOST, [&](int frame) {
        const uint64_t now = allocations();
        if (rested) frames.push_back(now - last);
        if (frames.size() == WATCHED) screen.finish();
        rested = rested || (frame >= settled && screen.readiness().rests);
        last   = now;
    });
    REQUIRE(frames.size() == WATCHED);
    return frames;
}

} // namespace

TEST("a frame's times give what the GPU took for a frame the GL backend drew, where the driver's timestamps have bits") {
    Screen screen;
    GLint bits = 0;
    glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    plainRoom(screen);
    const Watch& seen = watch(screen.game());
    FrameTimes times;
    // By then the GPU has passed a frame's span: a StreamRing keeps fewer frames in flight.
    screen.play(static_cast<int>(Vkm::OpenGL::TimerRing::FRAMES_HELD), [&](int) { times = seen.frame().times; });

    CHECK(times.gpu.has_value() == (bits > 0));
    if (times.gpu) CHECK(*times.gpu > 0.0);
}

TEST_WITH_INFO_LOG("a reflection probe placed in play past those its arrays have room for takes no other's bake: the frame after shows the room as it was, the new probe alone is baked, and the arrays there were go") {
    Screen screen;
    plainRoom(screen);
    const auto bakes = [] { return countInLog("Reflection probe baked"); };
    Picture before;
    Picture after;
    int  placed = 0;
    auto held   = bakes();
    int  ended  = 0;  // The frame the new probe was baked by.
    std::array<uint32_t, 2> arrays{};  // Irradiance and prefilter arrays at the end.
    const std::array<uint32_t, 2> ONE_EACH = {1, 1};
    screen.play(MOST, [&](int frame) {
        if (placed == 0) {
            if (frame < UNDER_WAY || !screen.readiness().ready()) return;
            placed = frame;
            held   = bakes();
            before = screen.picture();
            // Behind the eye, its box off everything it sees.
            const EntityId id = screen.scene().createEntity();
            Transform at;
            at.position = {3.5f, 0.5f, 3.5f};
            screen.scene().add(id, at);
            ReflectionProbe probe;
            probe.halfExtents = glm::vec3(0.3f);
            screen.scene().add(id, probe);
            return;
        }
        if (frame == placed + 1) after = screen.picture();
        if (ended == 0 && bakes() > held && screen.readiness().ready()) ended = frame;
        if (ended == 0) return;
        // The old arrays go, each a piece of its own, once no frame in flight reads them.
        arrays = {texturesOf("probe_irradiance"), texturesOf("probe_prefilter")};
        if (arrays == ONE_EACH) screen.finish();
    });
    REQUIRE(held > 0);
    REQUIRE(ended > 0);
    CHECK(arrays == ONE_EACH);
    CHECK(differing(before, after) < 0.002f);
    CHECK(bakes() == held + 1);
}

TEST("a volume whose grid is made finer has its targets made one a piece, its scratch grids the first, and is lit as one made so from the start") {
    const auto finer = [](Screen& screen, const Room& room) {
        screen.scene().get<IrradianceVolume>(room.volume).spacing = 1.0f;
    };
    FromTheLift held;
    {
        Arriving arrival;
        // Slow, so two targets made in one frame are of one piece.
        SlowWork& slow = arrival.screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        slow.setSlow(false);
        Room room;
        TextureNames textures;
        std::vector<std::string> made;  // The volume's targets made in a frame, for each frame that made one.
        constexpr size_t TARGETS = 3;
        arrival.playOver([&] { room = plainRoom(arrival.screen); }, [&] {
            finer(arrival.screen, room);
            slow.setSlow(true);
            textures.next();
        }, [&](int after) {
            std::string ones;
            for (const std::string& name : textures.next()) {
                if (name.rfind("irradiance_", 0) == 0) ones += (ones.empty() ? "" : " ") + name;
            }
            if (!ones.empty()) made.push_back(ones);
            if (made.size() >= TARGETS) slow.setSlow(false);
            return held.look(arrival, after);
        });
        std::string grids = "irradiance_sh";
        for (int i = 1; i < 2 * GLIrradianceVolume::SH_COEFFS; ++i) grids += " irradiance_sh";
        CHECK(made == std::vector<std::string>({grids, "irradiance_surfels", "irradiance_capture_depth"}));
        REQUIRE(!held.later.rgb.empty());
    }

    Arriving fresh;
    Room other;
    FromTheLift asMade;
    fresh.play([&] { plainRoom(fresh.screen); }, [&] {
        other = plainRoom(fresh.screen);
        finer(fresh.screen, other);
    }, [&](int after) { return asMade.look(fresh, after); });
    REQUIRE(!asMade.later.rgb.empty());
    const float apart = differing(held.later, asMade.later);
    const float mean  = meanApart(held.later, asMade.later);
    std::printf("  against a world made with it: %.4f apart, %.3f levels\n", apart, mean);
    CHECK(apart < 0.002f);
    CHECK(mean < 0.2f);
}

TEST("the shadow atlas lays out tiles of every size inside it and apart, refuses more than it has room for, and a tile keeps its picture while its place holds") {
    const Device device;
    GLShadowAtlas atlas;
    atlas.init(2048);
    const uint32_t full = atlas.tileResolution();

    // The sun's movers' tiles as the plan sizes them, then spots of every size down to the least.
    std::vector<uint32_t> sizes = {full, full, full, full / 2, full / 4, SHADOW_ATLAS_MIN_TILE_RES};
    sizes.resize(SHADOW_TILES_2D, SHADOW_ATLAS_MIN_TILE_RES);
    REQUIRE(atlas.layout(sizes));
    for (uint32_t a = 0; a < sizes.size(); ++a) {
        const glm::vec4 ta = atlas.tileUV(a);
        const bool inside  = ta.x >= 0.0f && ta.y >= 0.0f && ta.x + ta.z <= 1.0f && ta.y + ta.w <= 1.0f;
        CHECK(inside);
        CHECK_NEAR(ta.z / atlas.tileUV(0).z, static_cast<float>(sizes[a]) / static_cast<float>(full), 1e-6f);
        for (uint32_t b = a + 1; b < sizes.size(); ++b) {
            const glm::vec4 tb = atlas.tileUV(b);
            const bool apart   = ta.x >= tb.x + tb.z || tb.x >= ta.x + ta.z
                || ta.y >= tb.y + tb.w || tb.y >= ta.y + ta.w;
            CHECK(apart);
        }
    }
    std::vector<uint32_t> tooMany = sizes;
    tooMany.push_back(SHADOW_ATLAS_MIN_TILE_RES);
    CHECK(!atlas.layout(tooMany));
    CHECK(!atlas.layout(std::vector<uint32_t>(SHADOW_TILES_2D, full)));

    // A picture drawn in a tile stays while its place does, and goes when it moves or the atlas forgets.
    constexpr uint64_t PICTURE = 9;
    const uint32_t last = static_cast<uint32_t>(sizes.size()) - 1;
    REQUIRE(atlas.layout(sizes));
    atlas.begin2D();
    atlas.beginTile(last, PICTURE);
    REQUIRE(atlas.layout(sizes));
    CHECK(atlas.tileShows(last, PICTURE));
    std::vector<uint32_t> moved = sizes;
    moved[last] = full / 2;
    REQUIRE(atlas.layout(moved));
    CHECK(!atlas.tileShows(last, PICTURE));
    atlas.beginTile(last, PICTURE);
    atlas.invalidate();
    CHECK(!atlas.tileShows(last, PICTURE));
}

TEST("a frame of particles of every blend, trails among them, allocates nothing once their counts hold") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());

    // Each sort the pass makes: added cards and trails by texture, smoke, haze and alpha trails by depth.
    const auto emit = [&](const glm::vec3& at, ParticleBlend blend, ParticleRender render) {
        ParticleEmitter made;
        made.blend    = blend;
        made.render   = render;
        made.rate     = 40.0f;
        made.lifetime = {0.5f, 0.5f};
        const EntityId id = scene.createEntity();
        Transform pose;
        pose.position = at;
        scene.add(id, pose);
        scene.add(id, made);
    };
    emit({-1.0f, 1.0f, 0.0f}, ParticleBlend::Additive, ParticleRender::Billboard);
    emit({-0.5f, 1.0f, 0.0f}, ParticleBlend::Alpha, ParticleRender::Billboard);
    emit({0.0f, 1.0f, 0.0f}, ParticleBlend::Distortion, ParticleRender::Billboard);
    emit({0.5f, 1.0f, 0.0f}, ParticleBlend::Additive, ParticleRender::Trail);
    emit({1.0f, 1.0f, 0.0f}, ParticleBlend::Alpha, ParticleRender::Trail);

    // After a lifetime every emitter holds as many as it lets die.
    for (const uint64_t made : allocationsAtRest(screen, 60)) CHECK(made == 0u);
}

TEST("a frame of outlined boxes and a decal on a layered floor allocates nothing once their maps are in") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    MaterialAsset mapped;
    mapped.albedoTexture = texture(r, "test:checks", 8, TextureUsage::Color, [](uint32_t x, uint32_t y) {
        return glm::vec4(glm::vec3((x + y) % 2 == 0 ? 0.8f : 0.4f), 1.0f);
    });
    const MaterialHandle checks = r.add(std::move(mapped), "test:checked");
    MaterialAsset blended;
    blended.layers[0] = checks;
    blended.layerWeights = texture(r, "test:weights", 4, TextureUsage::Data, [](uint32_t, uint32_t) { return glm::vec4(1.0f, 0.0f, 0.0f, 0.0f); });
    addFloor(scene, shapes, r.add(std::move(blended), "test:blended"));
    for (const float x : {-1.5f, 1.5f}) scene.add(place(scene, shapes.cube, checks, {x, 0.5f, 0.0f}), Outline{});
    const EntityId mark = scene.createEntity();
    Transform down;
    down.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    scene.add(mark, down);
    Decal decal;
    decal.material = checks;
    decal.landsOn  = LandsOn::All;
    scene.add(mark, decal);
    addSun(scene);
    addEye(scene, {0.0f, 2.0f, 5.0f}, glm::vec3(0.0f));

    for (const uint64_t made : allocationsAtRest(screen)) CHECK(made == 0u);
}
