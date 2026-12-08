// The backend's parts that a picture would not single out.

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/buffer/timer_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "gl_backend.h"
#include "gl_shader_constants.h"
#include "frame/gl_gpu_timer.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_probe_manager.h"
#include "storage/light/gl_irradiance_volume.h"
#include "storage/light/gl_probe_array.h"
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

// Views are not counted.
class TexturesMade {
    public:
        TexturesMade() { s_create = std::exchange(glad_glCreateTextures, create); }
        ~TexturesMade() { glad_glCreateTextures = s_create; }

        TexturesMade(const TexturesMade& other) = delete;
        TexturesMade& operator=(const TexturesMade& other) = delete;

        TexturesMade(TexturesMade && other) = delete;
        TexturesMade& operator=(TexturesMade && other) = delete;

    public:
        uint32_t made() const { return s_made; }
        void clear() { s_made = 0; }

    private:
        static void GLAPIENTRY create(GLenum target, GLsizei count, GLuint* names) {
            s_made += static_cast<uint32_t>(count);
            s_create(target, count, names);
        }

    private:
        inline static PFNGLCREATETEXTURESPROC s_create = nullptr;
        inline static uint32_t                s_made   = 0;
};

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

std::set<GLuint> g_probeBake;       ///< A probe's irradiance programs; only its bake draws with them while the sky is at rest.
uint32_t         g_probeDraws = 0;  ///< Their draws while a DrawHook looks.

void lookForProbeBake() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    if (g_probeBake.count(static_cast<GLuint>(current)) > 0) ++g_probeDraws;
}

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

TEST("a lane's GPU timer holds spans where the driver's timestamps have bits, and none where they have none") {
    const Device device;
    GLint bits = 0;
    glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    CHECK((GLGpuTimer().slots() > 0u) == (bits > 0));
}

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

TEST_WITH_INFO_LOG("a volume moved in play is baked again into the textures it has, making again only what its captures alone draw with, which the resting bakes let go of") {
    Screen screen;
    const Room room = plainRoom(screen);
    TextureNames textures;
    std::vector<std::string> made;  // Since the last move.
    // Moved twice: the second bake finds every target of the volume's at its size.
    int  moves = 0;
    bool baked = false;
    screen.play(MOST, [&](int frame) {
        const std::vector<std::string> named = textures.next();
        made.insert(made.end(), named.begin(), named.end());
        if (frame < UNDER_WAY || !screen.readiness().ready()) return;
        if (countInLog("Irradiance volume baked") <= moves) return;
        if (moves == 2) {
            baked = true;
            screen.finish();
            return;
        }
        made.clear();
        screen.scene().get<Transform>(room.volume).position.x += 0.1f;
        ++moves;
    });
    REQUIRE(baked);
    for (const std::string& name : made) {
        std::printf("  made %s\n", name.c_str());
        const bool capturing = name == "irradiance_capture_depth" || name == "capture_shadow";
        CHECK(capturing);
    }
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

TEST("the probes' arrays grow or shrink a target or some layers a step, while the frames read those there are, each probe's layer kept, until the last") {
    const Device device;
    constexpr int SIDE  = static_cast<int>(RenderSettings::PROBE_RESOLUTIONS[0]);
    constexpr int LARGE = static_cast<int>(RenderSettings::PROBE_RESOLUTIONS[1]);
    GLSpentTextures spent;
    GLProbeArray arrays({2, SIDE}, spent);
    CHECK(!arrays.nextStep());
    // The two arrays a frame reads, and the cube a bake captures into.
    const auto boundAt = [](uint32_t unit, GLenum binding) {
        glActiveTexture(GL_TEXTURE0 + unit);
        GLint texture = 0;
        glGetIntegerv(binding, &texture);
        return static_cast<GLuint>(texture);
    };
    const auto read = [&] {
        arrays.bindIrradiance(0);
        arrays.bindPrefilter(1);
        return std::make_pair(boundAt(0, GL_TEXTURE_BINDING_CUBE_MAP_ARRAY), boundAt(1, GL_TEXTURE_BINDING_CUBE_MAP_ARRAY));
    };
    const auto captured = [&] {
        arrays.bindEnvCube(0);
        GLint width = 0;
        glGetTextureLevelParameteriv(boundAt(0, GL_TEXTURE_BINDING_CUBE_MAP), 0, GL_TEXTURE_WIDTH, &width);
        return width;
    };
    // Each probe's layer its own value, in both arrays and at every level.
    for (int layer = 0; layer < 2; ++layer) {
        const glm::vec4 value(static_cast<float>(layer + 1));
        for (int face = 0; face < 6; ++face) {
            arrays.attachIrradianceFace(layer, face);
            arrays.captureFbo().clearColor(0, value);
            for (int level = 0; level < GLProbeArray::PREFILTER_MIPS; ++level) {
                arrays.attachPrefilterFace(layer, face, level);
                arrays.captureFbo().clearColor(0, value);
            }
        }
    }
    const auto holds = [&](int layer) {
        const auto [irradiance, prefilter] = read();
        glm::vec4 soft(0.0f);
        glm::vec4 sharp(0.0f);
        glGetTextureSubImage(irradiance, 0, 0, 0, layer * 6 + 5, 1, 1, 1, GL_RGBA, GL_FLOAT, sizeof(soft), &soft);
        glGetTextureSubImage(prefilter, GLProbeArray::PREFILTER_MIPS - 1, 0, 0, layer * 6 + 5, 1, 1, 1, GL_RGBA, GL_FLOAT, sizeof(sharp), &sharp);
        return soft == glm::vec4(static_cast<float>(layer + 1)) && sharp == soft;
    };

    TexturesMade textures;
    const auto before = read();
    arrays.request({8, SIDE});
    uint32_t targets = 0;
    uint32_t copies  = 0;
    while (const std::optional<GLProbeArray::Step> step = arrays.nextStep()) {
        CHECK(read() == before);
        CHECK(arrays.capacity() == 2);
        textures.clear();
        CHECK(arrays.step(step->bytes) == step->bytes);
        CHECK(textures.made() == (step->copies ? 0u : 1u));
        ++(step->copies ? copies : targets);
        REQUIRE(targets + copies < 10u);
    }
    CHECK(targets == 2u);
    CHECK(copies == 2u);
    CHECK(arrays.capacity() == 8);
    CHECK(read() != before);
    CHECK(holds(0));
    CHECK(holds(1));
    // The two replaced are there while a frame in flight may read them, then each is freed in a frame of its own.
    CHECK(spent.count() == 2u);
    for (uint32_t frame = 1; frame < RETIRE_FRAMES; ++frame) spent.endFrame();
    CHECK(!spent.next());
    CHECK(glIsTexture(before.first) == GL_TRUE);
    spent.endFrame();
    // Two probes' cubes and the staging one's.
    constexpr uint64_t FACES = 6 * 3;
    const auto side = static_cast<uint64_t>(arrays.irradianceSize());
    REQUIRE(spent.next());
    CHECK(spent.next()->least == side * side * FACES);
    CHECK(spent.run(UINT64_MAX) == side * side * FACES);
    CHECK(glIsTexture(before.first) == GL_FALSE);
    CHECK(glIsTexture(before.second) == GL_TRUE);
    CHECK(!spent.next());
    spent.endFrame();
    REQUIRE(spent.next());
    CHECK(spent.run(UINT64_MAX) > side * side * FACES);
    CHECK(glIsTexture(before.second) == GL_FALSE);
    CHECK(spent.count() == 0u);

    // Less room keeps the first layers.
    arrays.request({2, SIDE});
    uint32_t steps = 0;
    for (; arrays.nextStep() && steps < 10; ++steps) arrays.step(arrays.nextStep()->bytes);
    CHECK(steps == 4u);
    CHECK(arrays.capacity() == 2);
    CHECK(holds(0));
    CHECK(holds(1));

    // No capture cube is held until a bake holds one. Another resolution, taken back once the cube has it: the cube is made again, and the arrays stay.
    CHECK(texturesOf("probe_env") == 0u);
    arrays.ensureCapture();
    CHECK(captured() == SIDE);
    const auto kept = read();
    arrays.request({2, LARGE});
    arrays.step(arrays.nextStep()->bytes);
    CHECK(captured() == LARGE);
    arrays.request({2, SIDE});
    REQUIRE(arrays.nextStep());
    arrays.step(arrays.nextStep()->bytes);
    CHECK(!arrays.nextStep());
    CHECK(captured() == SIDE);
    CHECK(read() == kept);
    CHECK(holds(1));
}

TEST("the probes' arrays asked for more room still, however far they have grown toward the last asked, are made at the new with every probe's layer in them") {
    const Device device;
    constexpr int SIDE  = static_cast<int>(RenderSettings::PROBE_RESOLUTIONS[0]);
    constexpr int STEPS = 4;  // Two targets made, then two probes' layers copied, one a step.
    for (int done = 0; done < STEPS; ++done) {
        GLSpentTextures spent;
        GLProbeArray arrays({2, SIDE}, spent);
        for (int layer = 0; layer < 2; ++layer) {
            for (int face = 0; face < 6; ++face) {
                arrays.attachIrradianceFace(layer, face);
                arrays.captureFbo().clearColor(0, glm::vec4(static_cast<float>(layer + 1)));
            }
        }
        arrays.request({4, SIDE});
        for (int step = 0; step < done; ++step) arrays.step(arrays.nextStep()->bytes);
        arrays.request({8, SIDE});
        int steps = 0;
        while (const std::optional<GLProbeArray::Step> step = arrays.nextStep()) {
            arrays.step(step->bytes);
            REQUIRE(++steps <= STEPS);
        }
        CHECK(steps == STEPS);
        CHECK(arrays.capacity() == 8);
        arrays.bindIrradiance(0);
        glActiveTexture(GL_TEXTURE0);
        GLint irradiance = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP_ARRAY, &irradiance);
        const auto array = static_cast<GLuint>(irradiance);
        GLint faces = 0;
        glGetTextureLevelParameteriv(array, 0, GL_TEXTURE_DEPTH, &faces);
        CHECK(faces == (arrays.capacity() + 1) * 6);
        for (int layer = 0; layer < 2; ++layer) {
            glm::vec4 held(0.0f);
            glGetTextureSubImage(array, 0, 0, 0, layer * 6 + 5, 1, 1, 1, GL_RGBA, GL_FLOAT, sizeof(held), &held);
            CHECK(held == glm::vec4(static_cast<float>(layer + 1)));
        }
    }
}

TEST_WITH_INFO_LOG("a probe past the room its arrays have, placed as a world starts over, keeps the loading screen until it is baked, however slowly the arrays grow") {
    const auto bakes = [] { return countInLog("Reflection probe baked"); };
    Arriving arrival;
    SlowWork& slow = arrival.screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    slow.setSlow(false);
    auto before = bakes();
    int  lifted = 0;
    arrival.playOver([&] {
        // With no volume, whose bake the probes' would wait for.
        arrival.screen.scene().destroyEntity(plainRoom(arrival.screen).volume);
    }, [&] {
        const EntityId id = arrival.screen.scene().createEntity();
        Transform at;
        at.position = {-2.5f, 1.0f, -2.5f};
        arrival.screen.scene().add(id, at);
        ReflectionProbe probe;
        probe.halfExtents = glm::vec3(1.0f);
        arrival.screen.scene().add(id, probe);
        before = bakes();
        slow.setSlow(true);
    }, [&](int after) {
        if (arrival.covered()) return false;
        lifted = after;
        return true;
    }, 4);
    std::printf("  lifted %d frames on, %d baked\n", lifted, static_cast<int>(bakes() - before));
    REQUIRE(lifted > 0);
    CHECK(bakes() == before + 1);
}

TEST_WITH_INFO_LOG("a probe placed while another's bake is under way, past the room there is, waits for the bake's end and the arrays after it: each is baked once, and the world shows as one made with both") {
    const auto place = [](Screen& screen, const Room& room) {
        screen.scene().get<Transform>(room.probe).position.x += 0.5f;
    };
    const auto add = [](Screen& screen) {
        const EntityId id = screen.scene().createEntity();
        Transform at;
        at.position = {-2.5f, 1.0f, -2.5f};
        screen.scene().add(id, at);
        ReflectionProbe probe;
        probe.halfExtents = glm::vec3(1.0f);
        screen.scene().add(id, probe);
    };
    // With no volume, whose bake the probes' would wait for.
    const auto bare = [](Screen& screen) {
        const Room room = plainRoom(screen);
        screen.scene().destroyEntity(room.volume);
        return room;
    };
    const auto bakes = [] { return countInLog("Reflection probe baked"); };

    FromTheLift held;
    {
        Arriving arrival;
        SlowWork& slow = arrival.screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        slow.setSlow(false);
        const DrawHook hook{lookForProbeBake};
        Room room;
        auto before = bakes();
        constexpr int STEPS = 4;  // Ticks a frame.
        int added = 0;  // The frame the second probe was placed after, once the first's bake reached its irradiance.
        arrival.playOver([&] { room = bare(arrival.screen); }, [&] {
            place(arrival.screen, room);
            slow.setSlow(true);
            g_probeBake  = programsIn("offline/ibl/irradiance");
            g_probeDraws = 0;
            before       = bakes();
        }, [&](int after) {
            if (added == 0 && g_probeDraws > 0) {
                REQUIRE(arrival.covered());
                REQUIRE(bakes() == before);
                added = after;
                add(arrival.screen);
                slow.setSlow(false);
            }
            return held.look(arrival, after);
        }, STEPS);
        std::printf("  placed %d frames on, %d baked\n", added, static_cast<int>(bakes() - before));
        REQUIRE(added > 0);
        REQUIRE(!held.later.rgb.empty());
        CHECK(bakes() == before + 2);
    }

    Arriving made;
    Room other;
    FromTheLift asMade;
    made.playOver([&] { other = bare(made.screen); }, [&] {
        place(made.screen, other);
        add(made.screen);
    }, [&](int after) { return asMade.look(made, after); });
    REQUIRE(!asMade.later.rgb.empty());
    const float apart = differing(held.later, asMade.later);
    const float mean  = meanApart(held.later, asMade.later);
    std::printf("  against a world made with both: %.4f apart, %.3f levels\n", apart, mean);
    CHECK(apart < 0.002f);
    CHECK(mean < 0.2f);
}

TEST("a volume whose grid is made finer has its targets made one a piece, its scratch grids the first, and is lit as one made so from the start") {
    const auto finer = [](Screen& screen, const Room& room) {
        IrradianceVolume& grid = screen.scene().get<IrradianceVolume>(room.volume);
        grid.resolutionX = 8;
        grid.resolutionY = 4;
        grid.resolutionZ = 8;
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
