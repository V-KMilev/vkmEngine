// The stand-ins, and a world warmed behind the loading screen: no frame of play draws a program in a state for the first time.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_sources.h"

#include "core/frame/arrival/scene_change.h"
#include "gl_backend.h"
#include "gl_shader_constants.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "base/container/paged_array.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_stand_ins.h"
#include "frame/gl_warming.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/ui_build.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"
#include "storage/gl_held_objects.h"
#include "storage/light/gl_lightmaps.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/arrival.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int MOST = 3000;  ///< The most frames a test waits for what it looks for.

// A program, and the state a driver finishes it for at its first draw: target formats, samples, blend, alpha to coverage, vertex streams. Empty for a dispatch.
struct Drawn {
    std::string program;
    std::string state;

    bool operator<(const Drawn& other) const { return std::tie(program, state) < std::tie(other.program, other.state); }
};

std::set<Drawn>       g_drawn;
std::set<GLuint>       g_programs;  // By GL name: two folders' programs may share a label.
std::map<GLuint, bool> g_computes;

bool computes(GLuint program) {
    const auto known = g_computes.find(program);
    if (known != g_computes.end()) return known->second;
    GLuint stages[8] = {};
    GLsizei count    = 0;
    glGetAttachedShaders(program, 8, &count, stages);
    bool compute = false;
    for (GLsizei i = 0; i < count; ++i) {
        GLint type = 0;
        glGetShaderiv(stages[i], GL_SHADER_TYPE, &type);
        compute = compute || type == GL_COMPUTE_SHADER;
    }
    g_computes[program] = compute;
    return compute;
}

GLint formatOf(GLint framebuffer, GLenum attachment) {
    GLint type = GL_NONE;
    glGetNamedFramebufferAttachmentParameteriv(framebuffer, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    GLint name = 0;
    if (type != GL_NONE) glGetNamedFramebufferAttachmentParameteriv(framebuffer, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    GLint format = 0;
    if (type == GL_TEXTURE) {
        GLint level = 0;
        glGetNamedFramebufferAttachmentParameteriv(framebuffer, attachment, GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL, &level);
        glGetTextureLevelParameteriv(static_cast<GLuint>(name), level, GL_TEXTURE_INTERNAL_FORMAT, &format);
    } else if (type == GL_RENDERBUFFER) {
        glGetNamedRenderbufferParameteriv(static_cast<GLuint>(name), GL_RENDERBUFFER_INTERNAL_FORMAT, &format);
    }
    return format;
}

std::string stateOf() {
    GLint framebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    std::string state = "samples " + std::to_string(samples) + ", targets";
    for (GLenum i = 0; i < 8; ++i) {
        GLint buffer = GL_NONE;
        glGetIntegerv(static_cast<GLenum>(GL_DRAW_BUFFER0 + i), &buffer);
        if (buffer == GL_NONE) continue;
        state += " " + std::to_string(framebuffer == 0 ? 0 : formatOf(framebuffer, static_cast<GLenum>(buffer)));
    }
    if (framebuffer != 0) state += ", depth " + std::to_string(formatOf(framebuffer, GL_DEPTH_ATTACHMENT));
    GLint source = 0;
    GLint target = 0;
    glGetIntegerv(GL_BLEND_SRC_RGB, &source);
    glGetIntegerv(GL_BLEND_DST_RGB, &target);
    state += glIsEnabled(GL_BLEND) ? ", blend " + std::to_string(source) + " " + std::to_string(target) : ", opaque";
    if (glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE)) state += ", coverage";
    GLint vertices = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertices);
    int streams = 0;
    for (GLuint a = 0; vertices != 0 && a < 16; ++a) {
        GLint on = 0;
        glGetVertexArrayIndexediv(static_cast<GLuint>(vertices), a, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &on);
        streams += on != 0;
    }
    return state + ", streams " + std::to_string(streams);
}

void lookAtDraw() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    if (current <= 0) return;
    const auto program = static_cast<GLuint>(current);
    g_programs.insert(program);
    g_drawn.insert({labelOf(program), computes(program) ? std::string() : stateOf()});
}

class Watch {
    public:
        Watch() {
            g_drawn.clear();
            g_programs.clear();
            g_computes.clear();
        }

    private:
        DrawHook m_hook{lookAtDraw};
};

std::map<GLuint, int> g_counted;  // Draws and dispatches by program; only the programs put in are counted.

void countDraw() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    const auto counted = g_counted.find(static_cast<GLuint>(current));
    if (counted != g_counted.end()) ++counted->second;
}

EntityId everything(Scene& scene, ResourceManager& r) {
    const Yard seen = yard(scene, r);
    scene.environment().fog.enabled = true;
    const Shapes shapes(r);

    MaterialAsset clear;
    clear.type   = MaterialType::Transparent;
    clear.albedo = {0.3f, 0.8f, 0.3f, 0.4f};
    const MaterialHandle seeThrough = r.add(std::move(clear), "test:clear");
    place(scene, shapes.cube, seeThrough, {-3.0f, 0.5f, 1.0f}, glm::vec3(0.6f));
    MaterialAsset cut;
    cut.type   = MaterialType::AlphaMask;
    cut.albedo = {0.8f, 0.8f, 0.3f, 0.7f};
    place(scene, shapes.cube, r.add(std::move(cut), "test:cut"), {3.0f, 0.5f, 1.0f}, glm::vec3(0.6f));

    // A box wholly bound to a one-bone rig at rest.
    SkeletonAsset rig;
    rig.bones       = {{"root", -1}};
    rig.inverseBind = {glm::mat4(1.0f)};
    rig.bindPose    = {BonePose{}};
    MeshAsset skinned = engineShape(EngineShapes::CUBE);
    skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
    skinned.skeleton = "test:rig";
    skinned.computeAndSetSkinRadius(rig);
    Animator posed;
    posed.skeleton = r.add(std::move(rig), "test:rig");
    const MeshHandle body = r.add(std::move(skinned), "test:skinned");
    const EntityId walker = place(scene, body, material(r, "test:posed", {0.6f, 0.4f, 0.2f}), {0.0f, 0.5f, -1.5f}, glm::vec3(0.6f));
    scene.add(walker, posed);

    // See-through too, posed as a plain and as a whole material: each a program of its own drawn blended.
    MaterialAsset coated;
    coated.type      = MaterialType::Transparent;
    coated.albedo    = {0.3f, 0.3f, 0.8f, 0.4f};
    coated.clearcoat = 0.5f;
    const MaterialHandle clearWhole = r.add(std::move(coated), "test:clearWhole");
    scene.add(place(scene, body, clearWhole, {-1.5f, 0.5f, -1.5f}, glm::vec3(0.6f)), posed);
    scene.add(place(scene, body, seeThrough, {1.5f, 0.5f, -1.5f}, glm::vec3(0.6f)), posed);
    TextureAsset halves;
    halves.params.width  = 2;
    halves.params.height = 2;
    for (int i = 0; i < 4; ++i) halves.pixelData.insert(halves.pixelData.end(), {128, 127, 0, 0});
    MaterialAsset layered;
    layered.layers[0]    = material(r, "test:under", {0.2f, 0.6f, 0.2f});
    layered.layers[1]    = material(r, "test:over", {0.6f, 0.2f, 0.6f});
    layered.layerWeights = r.add(std::move(halves), "test:halves");
    place(scene, shapes.cube, r.add(std::move(layered), "test:layered"), {0.0f, 0.5f, 2.5f}, glm::vec3(0.6f));
    Outline through;
    through.throughWalls = true;
    scene.add(walker, through);
    scene.add(seen.red, Outline{});

    Light spot;
    spot.type   = LightType::Spot;
    spot.radius = 8.0f;
    const EntityId cone = scene.createEntity();
    Transform above;
    above.position = {0.0f, 4.0f, 2.0f};
    above.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -1.0f, -0.5f)), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(cone, above);
    scene.add(cone, spot);
    const EntityId lamp = addLamp(scene, {2.0f, 1.5f, 2.0f}, glm::vec3(1.0f, 0.8f, 0.6f), 10.0f, 6.0f);
    scene.get<Light>(lamp).shadows = LightShadows::Live;

    const EntityId stain = scene.createEntity();
    Transform down;
    down.position = {1.0f, 0.0f, 2.0f};
    down.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    down.scale    = {1.0f, 1.0f, 0.4f};
    scene.add(stain, down);
    Decal decal;
    decal.material = material(r, "test:paint", {0.9f, 0.9f, 0.2f});
    decal.landsOn  = LandsOn::All;
    scene.add(stain, decal);

    const auto emit = [&](ParticleBlend blend, ParticleRender render, const glm::vec3& at) {
        const EntityId from = scene.createEntity();
        Transform pose;
        pose.position = at;
        scene.add(from, pose);
        ParticleEmitter emitter;
        emitter.blend    = blend;
        emitter.render   = render;
        emitter.rate     = 20.0f;
        emitter.lifetime = {2.0f, 2.0f};
        emitter.speed    = {0.5f, 0.5f};
        scene.add(from, emitter);
    };
    emit(ParticleBlend::Alpha, ParticleRender::Billboard, {-1.0f, 0.5f, 2.0f});
    emit(ParticleBlend::Additive, ParticleRender::Trail, {-0.5f, 0.5f, 2.0f});
    emit(ParticleBlend::Distortion, ParticleRender::Billboard, {0.5f, 0.5f, 2.0f});

    const MeshHandle plane = r.add(engineShape(EngineShapes::PLANE), "test:plane");
    MaterialAsset optics;
    optics.albedo    = {0.1f, 0.3f, 0.35f, 1.0f};
    optics.roughness = 0.05f;
    optics.ior       = 1.33f;
    const MaterialHandle wet = r.add(std::move(optics), "test:water");
    Water pond;
    pond.waterline = 1.0f;
    scene.add(place(scene, plane, wet, {0.0f, 0.2f, 0.0f}, {6.0f, 1.0f, 6.0f}), pond);
    Water sea;
    sea.waves = 1.0f;
    scene.add(place(scene, plane, wet, {0.0f, 0.0f, -20.0f}, {30.0f, 1.0f, 20.0f}), sea);
    return seen.eye;
}

} // namespace

TEST("every program a pass draws content with or a bake runs is drawn before a world first shows, every pass a setting turns on, fog and the procedural sky's among them though the world has no sky, but the chrome's and an editor's") {
    Screen screen;
    screen.scene().environment().sky.procedural = false;
    REQUIRE(screen.scene().environment().sky.hdrPath.empty());
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    RenderSettings every = screen.graphics().project();
    every.ssr         = every.gtao = every.bloom = every.autoExposure = every.occlusionCulling = true;
    every.renderScale = RenderSettings::MIN_RENDER_SCALE;
    screen.graphics().setProject(every);
    const Watch watch;
    // Until ready the frames draw the stand-ins. Then the loading screen over no world draws the chrome alone.
    SceneChange& change = screen.game().engine().sceneChange();
    std::set<GLuint> drawn;
    std::set<GLuint> chrome;
    int ready = 0;
    const int ended = screen.game().runUntil(MOST, [&](int frame) {
        if (ready == 0) {
            if (!screen.readiness().ready()) return false;
            ready = frame;
            drawn = std::exchange(g_programs, {});
            change.coverUntilReady();
            return false;
        }
        const std::set<GLuint> programs = std::exchange(g_programs, {});
        if (!change.covered()) return !chrome.empty();
        chrome.insert(programs.begin(), programs.end());
        return false;
    }, 0);
    REQUIRE(ended > 0);

    // The overlays are drawn where they first show. No game makes the programs of an editor's pictures: those of shaders/opengl/editor/ and a composite of their own.
    std::set<GLuint> elsewhere = chrome;
    elsewhere.merge(programsIn("overlay/"));
    elsewhere.merge(programsIn("editor/"));
    std::set<std::string> missed;
    for (const GLuint program : livePrograms()) {
        if (drawn.count(program) == 0 && elsewhere.count(program) == 0) missed.insert(labelOf(program));
    }
    missed.erase("composite+COVERAGE");
    for (const std::string& label : missed) std::printf("  not drawn before a world showed: %s\n", label.c_str());
    std::printf("  %zu programs drawn in the %d frames before, %zu by the chrome over no world\n", drawn.size(), ready, chrome.size());
    CHECK(missed.empty());
}

TEST("the frames before a world first shows are black as they draw the stand-ins") {
    Screen screen;
    yard(screen.scene(), screen.resources());
    const GLStandIns& standIns = screen.gl().standIns();
    bool  owing     = true;  // as the frame began
    int   owed      = 0;     // frames begun owing the stand-ins
    float brightest = 0.0f;  // the brightest of them, in levels
    float shown     = 0.0f;  // the first frame begun owing none
    const int ended = screen.game().runUntil(MOST, [&](int) {
        const float seen = luminance(screen.picture().mean());
        if (!owing) {
            shown = seen;
            return true;
        }
        ++owed;
        brightest = std::max(brightest, seen);
        owing     = standIns.due(screen.graphics().settings());
        return brightest >= 1.0f;
    }, 0);

    std::printf("  %d frames owed the stand-ins, the brightest %.2f levels; the world then %.2f\n", owed, static_cast<double>(brightest), static_cast<double>(shown));
    REQUIRE(ended > 0);
    CHECK(brightest < 1.0f);
    REQUIRE(owed > 1);
    REQUIRE(shown > 1.0f);
}

TEST("a slice of the stand-ins holds one kind of item, in its kind's meter, and settings that draw otherwise have the passes' and the water's drawn again once the round under way has ended") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms programs;
    GLSpentTextures spent;
    GLStandIns standIns{programs, spent};
    RenderSettings settings;
    RenderView frame;
    frame.viewportWidth  = frame.surfaceWidth  = 64;
    frame.viewportHeight = frame.surfaceHeight = 64;
    frame.settings       = &settings;
    // Each slice's meter, each slice given room for all that is left of its kind.
    std::vector<uint8_t> meters;
    const auto lay = [&] {
        const std::optional<FrameJob::Piece> piece = standIns.next(settings);
        if (!piece) return false;
        meters.push_back(piece->meter);
        REQUIRE(standIns.slice(frame, 100) > 0);
        return meters.size() < 10u;
    };
    const auto drawOtherwise = [&] { settings.msaaSamples = settings.msaaSamples == 4u ? 2u : 4u; };
    lay();
    drawOtherwise();  // amid the first round
    while (lay()) {}
    drawOtherwise();  // none left under the last
    while (lay()) {}

    REQUIRE(meters.size() == 7u);
    const uint8_t passes = meters[0];
    const uint8_t water  = meters[1];
    const uint8_t bakes  = meters[2];
    CHECK(passes != water);
    CHECK(water != bakes);
    CHECK(bakes != passes);
    CHECK(meters == (std::vector<uint8_t>{passes, water, bakes, passes, water, passes, water}));

    // Every scale under 1 runs the upscale, and so draws alike.
    settings.renderScale = RenderSettings::MIN_RENDER_SCALE;
    REQUIRE(standIns.due(settings));
    while (standIns.next(settings)) REQUIRE(standIns.slice(frame, 100) > 0);
    settings.renderScale = 0.5f * (RenderSettings::MIN_RENDER_SCALE + 1.0f);
    CHECK(!standIns.due(settings));
}

TEST("the stand-ins owed under the settings of one moment are drawn two rounds later at the most, though the settings change how they draw in every frame") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms programs;
    GLSpentTextures spent;
    GLStandIns standIns{programs, spent};
    RenderSettings settings;
    RenderView view;
    view.viewportWidth  = view.surfaceWidth  = 64;
    view.viewportHeight = view.surfaceHeight = 64;
    view.settings       = &settings;
    // One item a frame, the settings changed after each.
    const auto frame = [&] {
        REQUIRE(standIns.next(settings).has_value());
        CHECK(standIns.slice(view, 1) == 1u);
        settings.bloom = !settings.bloom;
    };
    frame();
    const uint32_t round = standIns.progress(settings).total;
    const uint64_t mark = standIns.roundFor(settings);
    uint32_t left = standIns.left(mark, settings);
    CHECK(left > round);
    CHECK(left < 2 * round);
    while (left > 0) {
        frame();
        const uint32_t now = standIns.left(mark, settings);
        REQUIRE(now < left);
        left = now;
    }
}

TEST("the stand-ins are owed again under settings that change how a pass's programs draw, and under no other") {
    Screen screen;
    const GLStandIns& standIns = screen.gl().standIns();
    REQUIRE(screen.game().runUntil(MOST, [&](int) { return !standIns.due(screen.graphics().settings()); }, 0) > 0);
    const RenderSettings drawn = screen.graphics().settings();
    const auto owedUnder = [&](const std::function<void(RenderSettings&)>& change) {
        RenderSettings other = drawn;
        change(other);
        return standIns.due(other);
    };
    CHECK(owedUnder([](RenderSettings& s) { s.msaaSamples = s.msaaSamples == 4u ? 2u : 4u; }));
    CHECK(owedUnder([](RenderSettings& s) { s.ssr = !s.ssr; }));
    CHECK(owedUnder([](RenderSettings& s) { s.gtao = !s.gtao; }));
    CHECK(owedUnder([](RenderSettings& s) { s.bloom = !s.bloom; }));
    CHECK(owedUnder([](RenderSettings& s) { s.autoExposure = !s.autoExposure; }));
    CHECK(owedUnder([](RenderSettings& s) { s.occlusionCulling = !s.occlusionCulling; }));
    CHECK(owedUnder([](RenderSettings& s) { s.renderScale = s.renderScale < 1.0f ? 1.0f : RenderSettings::MIN_RENDER_SCALE; }));
    // Progress counts under the settings asked of, before any slice is drawn under them.
    RenderSettings other = drawn;
    other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
    CHECK(standIns.progress(drawn).done == standIns.progress(drawn).total);
    CHECK(standIns.progress(other).done == 0u);
    CHECK(standIns.progress(other).total > 0u);

    // Those that set a uniform, a sampler or a target's size.
    CHECK(!owedUnder([](RenderSettings& s) { s.ssrHalfResolution = !s.ssrHalfResolution; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.tonemap = s.tonemap == Tonemap::ACES ? Tonemap::Hable : Tonemap::ACES; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.exposure += 1.0f; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.exposureMinimum += 1.0f; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.exposureMaximum += 1.0f; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.gradingLut += "look"; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.gradingStrength *= 0.5f; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.textureAnisotropy = s.textureAnisotropy == 1u ? 16u : 1u; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.shadowResolution = s.shadowResolution == 1024u ? 2048u : 1024u; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.softShadows = !s.softShadows; }));
    CHECK(!owedUnder([](RenderSettings& s) { s.probeResolution = s.probeResolution == 128u ? 256u : 128u; }));
}

TEST("the first frame of a world after the stand-ins' water draws its own water's ripples and shore whole, as the first with any water does") {
    // Ripple and shore draws in the world's first frame, by label; with @p again, the stand-ins' water was drawn just before it.
    const auto firstFrame = [](bool again) {
        // Millisecond frames: neither the ripples nor the shore comes due again within one.
        Screen screen(1000);
        everything(screen.scene(), screen.resources());
        const GLStandIns& standIns = screen.gl().standIns();
        const DrawHook hook{countDraw};
        bool asked = !again;  // whether the stand-ins were owed again, or need not be
        std::map<std::string, int> drawn;
        bool world = false;  // whether the next frame is the world's first
        const int ended = screen.game().runUntil(MOST, [&](int) {
            if (world) {
                for (const auto& [program, count] : g_counted) drawn[labelOf(program)] += count;
                return true;
            }
            if (standIns.due(screen.graphics().settings())) return false;
            if (!asked) {
                // Owe the passes' items again; their last is the water.
                asked = true;
                RenderSettings other = screen.graphics().settings();
                other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
                screen.graphics().set(other);
                return false;
            }
            world = true;
            g_counted.clear();
            for (const char* folder : {"scene/water/ripples", "scene/water/shore"}) {
                for (const GLuint program : programsIn(folder)) g_counted[program] = 0;
            }
            return false;
        }, 1);
        REQUIRE(ended > 0);
        return drawn;
    };
    const std::map<std::string, int> first = firstFrame(false);
    const std::map<std::string, int> after = firstFrame(true);
    for (const auto& [label, count] : first) std::printf("  %s: %d, %d after the stand-ins' water\n", label.c_str(), count, after.at(label));
    REQUIRE(first.at("ripples") > 0);
    REQUIRE(first.at("shore") > 0);
    CHECK(after == first);
}

TEST("a menu with no camera keeps its UI in play as the samples change, which owe the stand-ins again") {
    Screen screen;
    Scene& scene = screen.scene();
    // Over the whole frame, so a frame that lost it is dark.
    UIElement all;
    all.anchor   = {0.0f, 0.0f};
    all.pivot    = {0.0f, 0.0f};
    all.position = {0.0f, 0.0f};
    all.size     = {4000.0f, 1080.0f};
    UI::panel(scene, UI::canvas(scene, "test:menu"), all, glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
    const GLStandIns& standIns = screen.gl().standIns();
    int   changed = 0;     // the frame the samples changed after
    bool  owing   = true;  // after the frame before
    float shown   = 0.0f;  // the menu before the change, in levels
    int   owed    = 0;     // frames after the change that owed the stand-ins
    int   dark    = 0;     // of them, those that lost the menu
    screen.play(MOST, [&](int frame) {
        const bool due   = standIns.due(screen.graphics().settings());
        const float seen = luminance(screen.picture().mean());
        if (changed == 0) {
            // The frame after their last slice shows the menu.
            const bool past = !owing && !due;
            owing = due;
            if (!past) return;
            shown   = seen;
            changed = frame;
            RenderSettings other = screen.graphics().settings();
            other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
            screen.graphics().set(other);
            return;
        }
        if (due) {
            ++owed;
            dark += seen < 0.5f * shown ? 1 : 0;
        }
        if (!due || frame - changed == UNDER_WAY) screen.finish();
    });

    std::printf("  the menu %.2f levels; %d frames of play owed the stand-ins after, %d of them lost it\n", static_cast<double>(shown), owed, dark);
    REQUIRE(shown > 1.0f);
    REQUIRE(owed > 0);
    CHECK(dark == 0);
}

TEST("a world of every kind of thing draws nothing in play it did not draw behind the loading screen, in the state it drew it in") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    const Watch watch;
    std::set<Drawn> behind;
    std::set<Drawn> played;
    int lifted = 0;
    EntityId eye;
    arrival.play([] {}, [&] { eye = everything(screen.scene(), screen.resources()); }, [&](int after) {
        std::set<Drawn> frame = std::exchange(g_drawn, {});
        if (lifted == 0 && !arrival.covered()) lifted = after;
        if (lifted == 0) {
            behind.insert(frame.begin(), frame.end());
            return false;
        }
        played.insert(frame.begin(), frame.end());
        // Circles the world, so the eye sees each thing from each side.
        Transform& pose   = screen.scene().get<Transform>(eye);
        const float angle = 0.05f * static_cast<float>(after - lifted);
        pose.position = {6.0f * std::sin(angle), 2.0f, 6.0f * std::cos(angle)};
        pose.rotation = glm::quatLookAt(glm::normalize(-pose.position), glm::vec3(0.0f, 1.0f, 0.0f));
        return after - lifted >= 120;
    });
    REQUIRE(lifted > 0);

    std::set<Drawn> first;
    std::set_difference(played.begin(), played.end(), behind.begin(), behind.end(), std::inserter(first, first.end()));
    for (const Drawn& one : first) std::printf("  first drawn in play: %s, %s\n", one.program.c_str(), one.state.c_str());
    std::printf("  %zu drawn behind the screen, %zu in play\n", behind.size(), played.size());
    CHECK(first.empty());
}

TEST("a world's first decal, laid in play over every kind of thing, draws nothing it did not draw behind the loading screen, in the state it drew it in, and has the driver build no program again") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    const Watch watch;
    std::set<Drawn> behind;
    std::set<Drawn> played;
    std::optional<Rebuilds> rebuilds;
    int lifted = 0;
    const auto withoutDecals = [&] {
        Scene& scene = screen.scene();
        everything(scene, screen.resources());
        std::vector<EntityId> decals;
        scene.forEach<Decal>([&decals](EntityId id, const Decal&) { decals.push_back(id); });
        for (const EntityId id : decals) scene.destroyEntity(id);
    };
    arrival.play([] {}, withoutDecals, [&](int after) {
        std::set<Drawn> frame = std::exchange(g_drawn, {});
        if (lifted == 0 && !arrival.covered()) lifted = after;
        if (lifted == 0) {
            behind.insert(frame.begin(), frame.end());
            return false;
        }
        played.insert(frame.begin(), frame.end());
        if (after == lifted) {
            // One box over all of it, as paint thrown over everything.
            rebuilds.emplace();
            Scene& scene = screen.scene();
            const EntityId paint = scene.createEntity();
            Transform over;
            over.position = {0.0f, 0.5f, 0.0f};
            over.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
            over.scale    = {14.0f, 14.0f, 6.0f};
            scene.add(paint, over);
            Decal decal;
            decal.material = material(screen.resources(), "test:thrown", {0.9f, 0.2f, 0.2f});
            decal.landsOn  = LandsOn::All;
            scene.add(paint, decal);
        }
        return after - lifted >= 8;
    });
    REQUIRE(lifted > 0);
    REQUIRE(rebuilds.has_value());

    const auto drawnWith = [&played](const char* define) {
        return std::count_if(played.begin(), played.end(), [define](const Drawn& one) { return one.program.find(define) != std::string::npos; });
    };
    std::set<Drawn> first;
    std::set_difference(played.begin(), played.end(), behind.begin(), behind.end(), std::inserter(first, first.end()));
    for (const Drawn& one : first) std::printf("  first drawn in play: %s, %s\n", one.program.c_str(), one.state.c_str());
    const std::vector<std::string> rebuilt = rebuilds->all();
    for (const std::string& label : rebuilt) std::printf("  built again: %s\n", label.c_str());
    CHECK(drawnWith("+DECAL_CELLS") > 0);
    CHECK(first.empty());
    CHECK(rebuilt.empty());
}

TEST("things put into a world behind the loading screen after the world was drawn there are play's: one of a new look in each frame holds no screen, and none is drawn there") {
    Arriving arrival;
    Screen& screen     = arrival.screen;
    ResourceManager& r = screen.resources();
    Room room;
    MeshHandle sphere;
    int put = 0;
    uint32_t then = 0;  // Objects warmed when the first was put in.
    uint32_t last = 0;  // Objects warmed as the screen lifted.
    int lifted = 0;
    arrival.play([&] { litRoom(screen, room, glm::vec3(1.0f), false); }, [&] { litRoom(screen, room, glm::vec3(1.0f), true); }, [&](int after) {
        last = screen.gl().warming().done();
        if (!arrival.covered()) {
            lifted = after;
            return true;
        }
        if (!reached(screen, ArrivalStages::Stage::Captures)) return false;
        if (put == 0) {
            then   = last;
            sphere = Shapes(r).sphere;
        }
        MaterialAsset clear;
        clear.type   = MaterialType::Transparent;
        clear.albedo = {0.3f, 0.3f, 0.9f, 0.5f};
        const MaterialHandle look = r.add(std::move(clear), "test:late" + std::to_string(put++));
        place(screen.scene(), sphere, look, {0.0f, 1.0f, 0.0f}, glm::vec3(0.3f));
        return false;
    });

    std::printf("  %u things drawn, %d put in after, the screen lifted %d frames on\n", then, put, lifted);
    REQUIRE(put > 1);
    REQUIRE(then > 0);
    REQUIRE(lifted > 0);
    CHECK(last == then);
}

uint32_t addDraw(RenderObjects& objects, uint32_t material, uint32_t mesh) {
    ObjectDraw draw;
    draw.material.key = {material, 1};
    draw.mesh.key     = {mesh, 1};
    objects.draws.push_back(draw);
    return static_cast<uint32_t>(objects.draws.size() - 1);
}

void putObject(RenderObjects& objects, uint32_t material, uint32_t mesh) {
    objects.scene.push_back(addDraw(objects, material, mesh));
}

TEST("a world's warming lists an object for each material and mesh it has, a slice draws as many of them as it is given, and what the world adds after is not owed") {
    // Five of the seven bring a new material or mesh.
    RenderObjects objects;
    constexpr std::array<std::pair<uint32_t, uint32_t>, 7> looks = {{
        {1, 1}, {2, 1}, {3, 2}, {4, 2}, {1, 1}, {4, 2}, {1, 3}
    }};
    for (const auto& [material, mesh] : looks) putObject(objects, material, mesh);
    objects.serial = 1;
    GLWarming warming;
    CHECK(warming.left() == 0u);
    CHECK(warming.done() == 0u);
    warming.begin(objects);
    REQUIRE(warming.left() == 5u);

    CHECK(warming.slice(objects, 3).size() == 3u);
    CHECK(warming.left() == 2u);

    // Another world by its serial: the last object owed comes first, the fourth is gone, and one of a new look comes.
    RenderObjects moved;
    putObject(moved, 1, 3);
    putObject(moved, 9, 9);
    putObject(moved, 1, 1);
    moved.serial = 5;
    warming.follow(moved);
    REQUIRE(warming.left() == 1u);
    CHECK(warming.slice(moved, 3) == std::vector<uint32_t>{0});
    CHECK(warming.left() == 0u);
    CHECK(warming.done() == 4u);
    CHECK(warming.slice(moved, 2).empty());

    // Over the same world again, only what was not drawn is owed.
    warming.begin(moved);
    CHECK(warming.left() == 1u);
    warming.forget();
    CHECK(warming.left() == 0u);
    warming.begin(moved);
    CHECK(warming.left() == 3u);
}

TEST("a world's warming lists what only the eye sees too, such as the arms of a first-person game, and nothing in view twice") {
    RenderObjects objects;
    putObject(objects, 1, 1);
    const uint32_t arms = addDraw(objects, 2, 2);
    objects.visible = {0, arms};
    objects.serial  = 1;
    GLWarming warming;
    warming.begin(objects);
    REQUIRE(warming.left() == 2u);
    CHECK(warming.slice(objects, 2) == std::vector<uint32_t>{0, arms});
}

TEST("a world's warming lists again when the world loses its last object, which no list of the frame names, so no slice reads past the objects") {
    RenderObjects objects;
    putObject(objects, 1, 1);
    putObject(objects, 2, 2);
    objects.serial = 1;
    GLWarming warming;
    warming.begin(objects);
    REQUIRE(warming.left() == 2u);

    objects.scene.pop_back();
    objects.draws.resize(1);
    objects.allChanged = false;
    objects.changed.clear();
    objects.remade.clear();
    objects.serial = 2;
    REQUIRE(objects.followsOn(1));
    warming.follow(objects);
    CHECK(warming.left() == 1u);
    CHECK(warming.slice(objects, 2) == std::vector<uint32_t>{0});
}

TEST("a world the loading screen hides is not read while the stand-ins are drawn again there, as the samples changed, and is drawn whole once they are") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // Slow while the stand-ins are owed, so their slices spread over frames.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    Room room;
    int      standIns = 0;      // covered frames that still owed the stand-ins
    int      read     = 0;      // of them, those that said the next frame reads the world
    bool     owing    = false;  // after the frame before
    uint32_t drawn    = 0;      // the world's objects warmed by then
    int      early    = 0;      // frames begun owing them that warmed some of the world
    bool     whole    = false;  // whether the world was then drawn whole behind the screen
    arrival.play([&] { litRoom(screen, room, glm::vec3(1.0f), false); }, [&] {
        litRoom(screen, room, glm::vec3(1.0f), true);
        // Only the samples change.
        RenderSettings other = screen.graphics().settings();
        other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
        screen.graphics().set(other);
    }, [&](int) {
        if (!arrival.covered()) return true;
        const GLWarming& warming = screen.gl().warming();
        early += owing && warming.done() > drawn ? 1 : 0;
        drawn = warming.done();
        owing = screen.gl().standIns().due(screen.graphics().settings());
        if (owing) {
            ++standIns;
            read += screen.readiness().readsWorld ? 1 : 0;
        }
        slow.setSlow(owing);
        whole = whole || reached(screen, ArrivalStages::Stage::Captures);
        return false;
    });

    std::printf("  %d frames owed the stand-ins, %d of them read the world, %d drew of it\n", standIns, read, early);
    REQUIRE(standIns > 0);
    CHECK(read == 0);
    CHECK(early == 0);
    CHECK(whole);
}

TEST("a world whose stand-ins are drawn again behind the loading screen, its exposure adapting, shows from the lift as it goes on to: it adapts from none of their light") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // Slow while the stand-ins are owed, so their slices spread over frames.
    SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    RenderSettings adapting = screen.graphics().project();
    adapting.autoExposure = true;
    screen.graphics().setProject(adapting);
    // Exposure adapting; with @p samples, the samples changed too.
    const auto adapt = [&](bool samples) {
        RenderSettings other = screen.graphics().settings();
        other.autoExposure = true;
        if (samples) other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
        screen.graphics().set(other);
    };
    Room room;
    FromTheLift lift;
    int standIns = 0;  // covered frames that owed the stand-ins
    arrival.play([&] {
        litRoom(screen, room, glm::vec3(1.0f), false);
        adapt(false);
    }, [&] {
        litRoom(screen, room, glm::vec3(1.0f), true);
        adapt(true);
    }, [&](int after) {
        const bool owing = arrival.covered() && screen.gl().standIns().due(screen.graphics().settings());
        standIns += owing ? 1 : 0;
        slow.setSlow(owing);
        return lift.look(arrival, after);
    });

    REQUIRE(screen.graphics().settings().autoExposure);
    REQUIRE(standIns > 0);
    lift.check(screen.scene(), room);
}

constexpr auto CROWD = static_cast<uint32_t>(12 * PagedArray<glm::mat4>::PAGE);  ///< Twelve pages of objects, 3 MiB of matrices, so they go up over frames a piece at a time.

void crowd(Scene& scene, MeshHandle cube, MaterialHandle look, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec3 at(static_cast<float>(i % 64) - 32.0f, -10.0f, -static_cast<float>(i / 64));
        place(scene, cube, look, at, glm::vec3(0.5f));
    }
}

uint32_t doneSince(uint32_t& was, uint32_t now) {
    const uint32_t done = now >= was ? now - was : now;
    was = now;
    return done;
}

// A StreamRing persistently maps each buffer it makes: every region's at first, then each that a region moves to.
class RingCount {
    public:
        RingCount() { s_map = std::exchange(glad_glMapNamedBufferRange, map); made = 0; }
        ~RingCount() { glad_glMapNamedBufferRange = s_map; }

        RingCount(const RingCount& other) = delete;
        RingCount& operator=(const RingCount& other) = delete;

        RingCount(RingCount && other) = delete;
        RingCount& operator=(RingCount && other) = delete;

    public:
        static inline int made = 0;

    private:
        static void* GLAPIENTRY map(GLuint buffer, GLintptr offset, GLsizeiptr length, GLbitfield access) {
            if ((access & GL_MAP_PERSISTENT_BIT) != 0 && (access & GL_MAP_WRITE_BIT) != 0) ++made;
            return s_map(buffer, offset, length, access);
        }

    private:
        static inline PFNGLMAPNAMEDBUFFERRANGEPROC s_map = nullptr;
};

TEST("a world whose every object moves at once in play, posed or not, makes the frame's stream no larger there, as its room is made behind the loading screen a region a frame while its objects go up") {
    // Behind the eye, so the frames stream little but their places, which outgrow a stream's first size.
    constexpr int SIDE   = 128;
    constexpr int MOVERS = SIDE * SIDE;
    // Bones per posed mover, so the crowd's matrices outgrow the room its objects alone are given.
    const auto bones = static_cast<uint32_t>(GLObjectBuffer::mostBytes(MOVERS) / FILL_MARK / (MOVERS * sizeof(glm::mat4))) + 1;
    struct Crowd {
        int      movers = 0;
        uint32_t bones  = 0;  ///< Of each mover, 0 for one not posed.
    };
    // The last goes up in one frame, a piece of objects, with as many matrices.
    constexpr auto PIECE  = static_cast<int>(GLHeldObjects::PIECE);
    const auto pieceBones = bones * static_cast<uint32_t>(MOVERS / PIECE);
    const Crowd crowds[]  = {{MOVERS, 0}, {MOVERS, bones}, {PIECE, pieceBones}};
    for (const Crowd& crowd : crowds) {
        Arriving arrival;
        Screen& screen     = arrival.screen;
        ResourceManager& r = screen.resources();
        // Covered frames slow, so each takes a piece of the crowd, and a buffer made in any is counted.
        screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        std::vector<EntityId> movers;
        const auto arrive = [&] {
            yard(screen.scene(), r);
            MeshHandle shape = Shapes(r).cube;
            AssetRef<SkeletonAsset> rig;
            if (crowd.bones > 0) {
                SkeletonAsset many;
                for (uint32_t b = 0; b < crowd.bones; ++b) {
                    many.bones.push_back({"bone" + std::to_string(b), static_cast<int>(b) - 1});
                }
                many.inverseBind.assign(crowd.bones, glm::mat4(1.0f));
                many.bindPose.assign(crowd.bones, BonePose{});
                // Wholly bound to the first bone.
                MeshAsset skinned = engineShape(EngineShapes::CUBE);
                skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
                skinned.skeleton = "test:many";
                skinned.computeAndSetSkinRadius(many);
                rig   = r.add(std::move(many), "test:many");
                shape = r.add(std::move(skinned), "test:skinned");
            }
            const MaterialHandle look = material(r, "test:crowd", glm::vec3(0.6f));
            for (int i = 0; i < crowd.movers; ++i) {
                const glm::vec3 at(static_cast<float>(i % SIDE - SIDE / 2), 0.5f, 60.0f + static_cast<float>(i / SIDE));
                const EntityId id = place(screen.scene(), shape, look, at, glm::vec3(0.5f));
                screen.scene().get<Mesh>(id).castShadows = false;
                if (crowd.bones > 0) {
                    Animator animator;
                    animator.skeleton = rig;
                    screen.scene().add(id, animator);
                }
                movers.push_back(id);
            }
        };

        const RingCount rings;
        int behind   = 0;     // Buffers made from the crowd's arrival to the last covered frame.
        int counted  = 0;     // Those made by the frame before.
        int most     = 0;     // The most made in one frame.
        int going    = 0;     // Those made by the frames that began with its objects still going up.
        bool goingUp = true;  // Whether the next frame begins so.
        int shown    = 0;
        arrival.play([&] { yard(screen.scene(), r); }, [&] {
            RingCount::made = 0;
            arrive();
        }, [&](int) {
            most    = std::max(most, RingCount::made - counted);
            counted = RingCount::made;
            if (goingUp) going = RingCount::made;
            goingUp = !reached(screen, ArrivalStages::Stage::Warming);
            if (arrival.covered()) {
                behind = RingCount::made;
                return false;
            }
            for (const EntityId id : movers) screen.scene().get<Transform>(id).position.y += 0.1f;
            return ++shown > 3;
        });

        const int made = RingCount::made;
        std::printf(
            "  %d movers of %u bones: %d stream buffers made behind the screen, %d as its objects went up,"
            " %d at most a frame, %d in play\n",
            crowd.movers,
            crowd.bones,
            behind,
            going,
            most,
            made - behind
        );
        REQUIRE(shown > 3);
        // Each region moved to a larger buffer once, in a frame of its own.
        CHECK(behind == static_cast<int>(Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT));
        CHECK(most == 1);
        CHECK(going == behind);
        CHECK(made == behind);
    }
}

void lampLit(Scene& scene, ResourceManager& r) {
    const MeshHandle block    = r.add(engineShape(EngineShapes::CUBE), "test:block");
    const MaterialHandle look = material(r, "test:slab", glm::vec3(0.7f));
    scene.get<Mesh>(place(scene, block, look, {0.0f, 0.1f, 0.0f}, {4.0f, 0.2f, 4.0f})).movable = false;
    scene.get<Mesh>(place(scene, block, look, {0.0f, 0.7f, 0.0f})).movable = false;
    const EntityId lamp = addLamp(scene, {-1.5f, 2.5f, 1.5f}, glm::vec3(1.0f), 10.0f, 6.0f);
    scene.get<Light>(lamp).shadows = LightShadows::Baked;
}

TEST("a world started over past its frames' work sends its objects up and places them in its lightmaps a smallest piece each at a time, and warms none of it before both are done") {
    for (const bool lit : {false, true}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        Scene& scene   = screen.scene();
        screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        // Objects and places up after the frame before, and the most of each a covered frame sent up.
        uint32_t written    = 0;
        uint32_t sentMost   = 0;
        uint32_t placed     = 0;
        uint32_t placesMost = 0;

        int  rising  = 0;      // covered frames after which its objects were partly up
        int  partial = 0;      // and its places
        bool kept    = !lit;   // whether its lightmaps were kept through the start over
        bool ready   = false;  // whether every object was up and placed after the frame before
        bool drawn   = false;  // whether some of it was warmed
        bool early   = false;  // whether that was before it was ready
        arrival.playOver([&] {
            ResourceManager& r = screen.resources();
            yard(scene, r);
            if (lit) lampLit(scene, r);
            const Shapes shapes(r);
            crowd(scene, shapes.cube, material(r, "test:crowd", glm::vec3(0.5f)), CROWD);
        }, [&] {
            const GLBackend& gl = screen.gl();
            written = gl.objects().written().done();
            placed  = gl.lightmaps().written().done();
            // The crowd goes up after these meshes, as a world is read once its assets are up.
            ResourceManager& r = screen.resources();
            const MaterialHandle look = material(r, "test:late", glm::vec3(0.5f));
            for (int i = 0; i < 3; ++i) {
                const MeshHandle late = r.add(engineShape(EngineShapes::SPHERE), "test:late" + std::to_string(i));
                place(scene, late, look, {static_cast<float>(i), 0.5f, -2.0f}, glm::vec3(0.2f));
            }
        }, [&](int) {
            const GLBackend& gl = screen.gl();
            const GLLightmaps& lightmaps = gl.lightmaps();
            if (gl.warming().done() > 0) {
                drawn = true;
                early = !ready;
                return true;
            }
            if (!arrival.covered()) return true;
            const GLHeldObjects& objects = gl.objects().written();
            const GLHeldObjects& places  = lightmaps.written();
            kept    = kept || lightmaps.any();
            ready   = objects.isComplete() && places.isComplete();
            rising  += objects.done() > 0 && !objects.isComplete() ? 1 : 0;
            partial += places.done() > 0 && !places.isComplete() ? 1 : 0;
            sentMost   = std::max(sentMost, doneSince(written, objects.done()));
            placesMost = std::max(placesMost, doneSince(placed, places.done()));
            return false;
        });

        std::printf(
            "  %s: at most %u objects and %u places up in a frame; %d with its places partly up\n",
            lit ? "lit" : "unlit",
            sentMost,
            placesMost,
            partial
        );
        REQUIRE(kept);
        REQUIRE(drawn);
        CHECK(sentMost <= GLHeldObjects::PIECE);
        // Unlit, every object counts as placed at once (GLLightmaps::written()).
        if (lit) CHECK(placesMost <= GLHeldObjects::PIECE);
        CHECK(!early);
        REQUIRE(rising > 0);
        if (lit) REQUIRE(partial > 0);
    }
}

TEST("a world started over again while its objects and their lightmap places are going up has both go up over frames again, neither whole in a frame") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    // Objects and places up after the frame before, and the most of each a frame sent up after the second start over.
    uint32_t written    = 0;
    uint32_t sentMost   = 0;
    uint32_t placed     = 0;
    uint32_t placesMost = 0;
    int      again      = 0;      // the frame it started over again after
    bool     kept       = false;  // whether its lightmaps were kept
    arrival.playOver([&] {
        ResourceManager& r = screen.resources();
        yard(scene, r);
        lampLit(scene, r);
        const Shapes shapes(r);
        crowd(scene, shapes.cube, material(r, "test:crowd", glm::vec3(0.5f)), CROWD);
    }, [&] {
        written = screen.gl().objects().written().done();
        placed  = screen.gl().lightmaps().written().done();
    }, [&](int after) {
        const GLBackend& gl = screen.gl();
        const GLLightmaps& lightmaps = gl.lightmaps();
        kept = kept || lightmaps.any();
        if (!arrival.covered()) return true;
        const uint32_t sent = doneSince(written, gl.objects().written().done());
        const uint32_t up   = doneSince(placed, lightmaps.written().done());
        if (again > 0) {
            sentMost   = std::max(sentMost, sent);
            placesMost = std::max(placesMost, up);
            return false;
        }
        // Both under way: start the same world over.
        if (!gl.objects().written().isComplete() && !lightmaps.written().isComplete() && placed > 0) {
            again = after;
            arrival.startOver([] {});
        }
        return false;
    });
    std::printf(
        "  started over again after frame %d: then at most %u objects and %u places up in a frame\n",
        again,
        sentMost,
        placesMost
    );
    REQUIRE(kept);
    REQUIRE(again > 0);
    CHECK(sentMost <= GLHeldObjects::PIECE);
    CHECK(placesMost <= GLHeldObjects::PIECE);
}

TEST("an object of a material new to a world whose lightmap places are part way up behind the loading screen has neither them nor its objects begun again") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    MeshHandle cube;
    uint32_t written = 0;      // its objects up after the frame before, and its places
    uint32_t placed  = 0;
    int      came    = 0;      // the frame the object came after
    bool     begun   = false;  // whether what was up was begun again
    bool     whole   = false;  // whether the rest went up
    arrival.playOver([&] {
        ResourceManager& r = screen.resources();
        yard(scene, r);
        lampLit(scene, r);
        cube = Shapes(r).cube;
        crowd(scene, cube, material(r, "test:crowd", glm::vec3(0.5f)), CROWD);
    }, [&] {}, [&](int after) {
        if (!arrival.covered()) return true;
        const GLBackend& gl = screen.gl();
        const GLHeldObjects& objects = gl.objects().written();
        const GLHeldObjects& places  = gl.lightmaps().written();
        if (came > 0) {
            begun = begun || places.done() < placed || objects.done() < written;
            whole = objects.isComplete() && places.isComplete();
        } else if (gl.lightmaps().any() && places.done() > 0 && !places.isComplete()) {
            came = after;
            crowd(scene, cube, material(screen.resources(), "test:late", glm::vec3(0.5f)), 1);
        }
        written = objects.done();
        placed  = places.done();
        return whole;
    });

    std::printf("  an object more after frame %d\n", came);
    REQUIRE(came > 0);
    CHECK(!begun);
    CHECK(whole);
}

TEST_WITH_INFO_LOG("a world whose fixed meshes are moved in every frame behind the loading screen is shown once it is up whole, and the world after it goes up in pieces again") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // Slow until the world is drawn whole, then at speed for its lightmaps.
    SlowWork& slow    = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    constexpr int CAP = 1000;  // The most frames the screen may cover it.
    std::vector<EntityId> fixed;
    int lifted = 0;  // the frame the screen lifted in
    bool keeps = false;  // whether it was whole in the last covered frame
    uint32_t written  = 0;      // the next world's objects up after the frame before
    uint32_t sentMost = 0;      // the most of them a frame sent up
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        yard(scene, screen.resources());
        lampLit(scene, screen.resources());
        const Shapes shapes(screen.resources());
        const MaterialHandle look = material(screen.resources(), "test:crowd", glm::vec3(0.5f));
        for (uint32_t i = 0; i < 64; ++i) {
            fixed.push_back(place(scene, shapes.cube, look, {static_cast<float>(i) - 32.0f, -10.0f, 0.0f}, glm::vec3(0.5f)));
            scene.get<Mesh>(fixed.back()).movable = false;
        }
        // More than a piece, so a world begun again in each frame would never be whole.
        crowd(scene, shapes.cube, look, GLHeldObjects::PIECE);
    }, [&](int after) {
        const GLBackend& gl = screen.gl();
        if (lifted == 0) {
            if (arrival.covered()) {
                keeps = gl.objects().written().isComplete();
                for (const EntityId one : fixed) scene.get<Transform>(one).position.y += 0.01f;
                if (reached(screen, ArrivalStages::Stage::Captures)) slow.setSlow(false);
                return after >= CAP;
            }
            lifted = after;
            slow.setSlow(true);
            arrival.start([&] {
                yard(scene, screen.resources());
                const Shapes shapes(screen.resources());
                crowd(scene, shapes.cube, material(screen.resources(), "test:crowd", glm::vec3(0.5f)), 3 * GLHeldObjects::PIECE);
            });
            written = gl.objects().written().done();
            return false;
        }
        sentMost = std::max(sentMost, doneSince(written, gl.objects().written().done()));
        return gl.objects().written().isComplete() && gl.objects().written().total() > 3 * GLHeldObjects::PIECE;
    });

    std::printf("  lifted %d frames on; then at most %u objects up in a frame\n", lifted, sentMost);
    REQUIRE(lifted > 0);
    CHECK(keeps);
    REQUIRE(sentMost > 0u);
    CHECK(sentMost <= GLHeldObjects::PIECE);
}

TEST_WITH_INFO_LOG("a world arriving behind the loading screen with lightmaps to bake, an object spawned into it every covered frame, has the screen lift over it ready, its lightmaps baked") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    MeshHandle     cube;
    MaterialHandle look;
    int  spawned = 0;
    int  lifted  = 0;      // the frame the screen lifted in
    bool baked   = false;  // whether its lightmaps were shown by then
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        Scene& scene = screen.scene();
        ResourceManager& r = screen.resources();
        yard(scene, r);
        lampLit(scene, r);
        cube = Shapes(r).cube;
        look = material(r, "test:spawned", glm::vec3(0.5f));
    }, [&](int after) {
        if (!arrival.covered()) {
            lifted = after;
            baked  = screen.gl().lightmaps().any();
            return true;
        }
        crowd(screen.scene(), cube, look, 1);
        ++spawned;
        return false;
    });

    std::printf("  lifted %d frames on, %d objects spawned\n", lifted, spawned);
    REQUIRE(lifted > 0);
    CHECK(baked);
}

// The streams copy into video memory with it.
class CopyCount {
    public:
        CopyCount() { s_copy = std::exchange(glad_glCopyNamedBufferSubData, copy); }
        ~CopyCount() { glad_glCopyNamedBufferSubData = s_copy; }

        CopyCount(const CopyCount& other) = delete;
        CopyCount& operator=(const CopyCount& other) = delete;

        CopyCount(CopyCount && other) = delete;
        CopyCount& operator=(CopyCount && other) = delete;

    public:
        static inline GLuint   into  = 0;  ///< The buffer counted.
        static inline uint64_t bytes = 0;

    private:
        static void GLAPIENTRY copy(GLuint from, GLuint to, GLintptr read, GLintptr write, GLsizeiptr size) {
            if (to == into) bytes += static_cast<uint64_t>(size);
            s_copy(from, to, read, write, size);
        }

    private:
        static inline PFNGLCOPYNAMEDBUFFERSUBDATAPROC s_copy = nullptr;
};

GLuint matricesOf(const GLBackend& gl) {
    gl.objects().bind();
    GLint buffer = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, GLBindings::SSBOBindingPoints::INSTANCE_MODELS, &buffer);
    return static_cast<GLuint>(buffer);
}

TEST("the first frames of play after a world arrives behind the loading screen send none of its objects up again, the occlusion cull on") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    RenderSettings culled = screen.graphics().project();
    culled.occlusionCulling = true;
    screen.graphics().setProject(culled);
    const CopyCount copies;
    int played    = 0;
    uint64_t most = 0;    // the most bytes of matrices a frame of play sent up
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        Scene& scene = screen.scene();
        ResourceManager& r = screen.resources();
        yard(scene, r);
        const Shapes shapes(r);
        crowd(scene, shapes.cube, material(r, "test:crowd", glm::vec3(0.5f)), CROWD);
    }, [&](int) {
        if (!arrival.covered()) {
            most = std::max(most, CopyCount::bytes);
            ++played;
        }
        CopyCount::bytes = 0;
        CopyCount::into  = matricesOf(screen.gl());
        return played == 2;
    });

    std::printf("  at most %llu bytes of matrices sent up in a frame of play\n", static_cast<unsigned long long>(most));
    REQUIRE(played == 2);
    CHECK(most < CROWD * sizeof(glm::mat4));
}

TEST("a crowd put into a shown world behind the loading screen past its frames' share holds the screen until every object of it is up and, its lightmaps kept, placed in them, though nothing of it is new to draw") {
    for (const bool lit : {false, true}) {
        Arriving arrival;
        Screen& screen = arrival.screen;
        // At speed for the lightmaps; slow once the crowd comes, so it takes many frames.
        SlowWork& slow = screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
        slow.setSlow(false);
        MeshHandle     cube;
        MaterialHandle look;
        int  lifts    = 0;      // the screen lifting: over the world, then over the crowd
        int  partial  = 0;      // covered frames after which the crowd was partly up or placed
        int  unplaced = 0;      // of them, those with places not all sent up
        bool held     = true;   // whether each of them still covered and owed a step
        bool kept     = !lit;   // whether the lightmaps were kept through the crowd's coming
        arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
            Scene& scene = screen.scene();
            ResourceManager& r = screen.resources();
            yard(scene, r);
            if (lit) lampLit(scene, r);
            cube = Shapes(r).cube;
            look = material(r, "test:crowd", glm::vec3(0.5f));
            crowd(scene, cube, look, 1);
        }, [&](int) {
            const bool covered  = arrival.covered();
            const GLBackend& gl = screen.gl();
            if (lifts == 0 && !covered) {
                // The one cube was drawn behind the screen, so nothing of the crowd is new to draw.
                ++lifts;
                kept = kept || gl.lightmaps().any();
                screen.game().engine().sceneChange().coverUntilReady();
                crowd(screen.scene(), cube, look, CROWD);
                slow.setSlow(true);
                return false;
            }
            if (lifts == 0) return false;
            kept = kept && (!lit || gl.lightmaps().any());
            const bool up     = gl.objects().written().isComplete();
            const bool placed = gl.lightmaps().written().isComplete();
            if (!up || !placed) {
                ++partial;
                unplaced += placed ? 0 : 1;
                const ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
                held = held && covered && arriving && arriving->left() > 0;
            }
            return !covered;
        });

        std::printf("  %s: %d covered frames with the crowd partly up or placed, %d of them with some not placed\n", lit ? "lit" : "unlit", partial, unplaced);
        REQUIRE(kept);
        REQUIRE(partial > 0);
        if (lit) REQUIRE(unplaced > 0);
        CHECK(held);
    }
}
