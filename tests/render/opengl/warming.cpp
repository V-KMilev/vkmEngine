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

EntityId everything(Scene& scene, ResourceManager& r) {
    const Yard seen = yard(scene, r);
    scene.environment().fog.enabled    = true;
    scene.environment().weather.clouds = 0.5f;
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
    screen.drawStandIns();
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

TEST("frames are black until a world first shows, and never as its settings change in play") {
    // With no camera the menu is all there is. It is over the whole frame, so a frame that lost it is dark.
    Screen screen;
    screen.drawStandIns();
    Scene& scene = screen.scene();
    UIElement all;
    all.anchor   = {0.0f, 0.0f};
    all.pivot    = {0.0f, 0.0f};
    all.position = {0.0f, 0.0f};
    all.size     = {4000.0f, 1080.0f};
    UI::panel(scene, UI::canvas(scene, "test:menu"), all, glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));

    const GLStandIns& standIns = screen.gl().standIns();
    bool owing = true;  // As the frame began.
    int before = 0;  // Frames begun owing the stand-ins before the menu showed.
    float brightest = 0.0f;  // The brightest of them, in levels.
    int changed = 0;  // The first frame begun owing none, after which the samples change.
    float shown = 0.0f;  // Its light.
    int after = 0;  // Frames since that owed the stand-ins.
    float darkest = 255.0f;  // The darkest of them.
    const int ended = screen.game().runUntil(MOST, [&](int frame) {
        const float seen = luminance(screen.picture().mean());
        const bool began = std::exchange(owing, standIns.due(screen.graphics().settings()));
        if (changed > 0) {
            if (!owing) return true;
            ++after;
            darkest = std::min(darkest, seen);
            return frame - changed == UNDER_WAY;
        }
        if (began) {
            ++before;
            brightest = std::max(brightest, seen);
            return false;
        }
        changed = frame;
        shown   = seen;
        RenderSettings other = screen.graphics().settings();
        other.msaaSamples = other.msaaSamples == 4u ? 2u : 4u;
        screen.graphics().set(other);
        return false;
    });

    std::printf("  %d frames before the menu, %d after\n", before, after);
    REQUIRE(ended > 0);
    REQUIRE(before > 1);
    REQUIRE(shown > 1.0f);
    REQUIRE(after > 0);
    CHECK(brightest < 1.0f);
    CHECK(darkest >= 0.5f * shown);
}

TEST("the stand-ins are owed again under settings that change how a pass's programs draw, and under no other") {
    Screen screen;
    screen.drawStandIns();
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

TEST("play draws nothing for the first time, not even a world's first decal") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    screen.drawStandIns();
    const Watch watch;
    constexpr int THROWN  = 8;    // Frames played with the eye still, once the decal is laid.
    constexpr int CIRCLED = 120;  // Frames played as the eye goes round.
    std::set<Drawn> behind;
    std::set<Drawn> played;
    std::optional<Rebuilds> rebuilds;
    std::vector<std::string> rebuilt;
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
        const int since = after - lifted;
        Scene& scene    = screen.scene();
        if (since == 0) {
            // One box over all of it, as paint thrown over everything.
            rebuilds.emplace();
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
        if (since < THROWN) return false;
        if (since == THROWN) {
            rebuilt = rebuilds->all();
            rebuilds.reset();
        }
        // Round the world, so the eye sees each thing from each side.
        Transform& pose   = scene.get<Transform>(eye);
        const float angle = 0.05f * static_cast<float>(since - THROWN);
        pose.position = {6.0f * std::sin(angle), 2.0f, 6.0f * std::cos(angle)};
        pose.rotation = glm::quatLookAt(glm::normalize(-pose.position), glm::vec3(0.0f, 1.0f, 0.0f));
        return since >= THROWN + CIRCLED;
    });
    REQUIRE(lifted > 0);

    std::set<Drawn> first;
    std::set_difference(played.begin(), played.end(), behind.begin(), behind.end(), std::inserter(first, first.end()));
    for (const Drawn& one : first) std::printf("  first drawn in play: %s, %s\n", one.program.c_str(), one.state.c_str());
    for (const std::string& label : rebuilt) std::printf("  built again by the driver: %s\n", label.c_str());
    CHECK(std::any_of(played.begin(), played.end(), [](const Drawn& one) {
        return one.program.find("+DECAL_CELLS") != std::string::npos;
    }));
    CHECK(first.empty());
    CHECK(rebuilt.empty());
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

TEST("a world's warming draws each of its materials and meshes once, and owes nothing for what comes after") {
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

    // Another world by its serial: the last object owed comes first, the fourth is gone, and two of a new look come. One of these is a player's arms, which only the eye sees.
    RenderObjects moved;
    putObject(moved, 1, 3);
    putObject(moved, 9, 9);
    putObject(moved, 1, 1);
    const uint32_t arms = addDraw(moved, 7, 7);
    moved.visible = {0, arms};
    moved.serial  = 5;
    warming.follow(moved);
    REQUIRE(warming.left() == 1u);
    CHECK(warming.slice(moved, 3) == std::vector<uint32_t>{0});
    CHECK(warming.left() == 0u);
    CHECK(warming.done() == 4u);
    CHECK(warming.slice(moved, 2).empty());

    // Over the same world again, only what was not drawn is owed.
    warming.begin(moved);
    CHECK(warming.left() == 2u);
    warming.forget();
    CHECK(warming.left() == 0u);
    warming.begin(moved);
    CHECK(warming.slice(moved, 4) == std::vector<uint32_t>{0, 1, 2, arms});

    // The last object goes, which no list of the frame names.
    warming.forget();
    warming.begin(moved);
    REQUIRE(warming.left() == 4u);
    moved.visible = {0};
    moved.draws.resize(arms);
    moved.allChanged = false;
    moved.changed.clear();
    moved.remade.clear();
    moved.serial = 6;
    REQUIRE(moved.followsOn(5));
    warming.follow(moved);
    CHECK(warming.left() == 3u);
    CHECK(warming.slice(moved, 4) == std::vector<uint32_t>{0, 1, 2});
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
