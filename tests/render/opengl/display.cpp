// How the frame is shown: its exposure, tone, grade, debug views, scale and the tiers a player picks.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <limits>
#include <vector>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "convention/gl_bindings.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "core/graphics.h"
#include "core/player_settings.h"
#include "core/render_mode.h"
#include "core/system.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/ui_build.h"
#include "gl_backend.h"
#include "gl_shader_constants.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "resource/asset/terrain_asset.h"
#include "system/render/exposure.h"
#include "system/render/screenshot.h"
#include "system/ui/ui_fonts.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

template<typename Change>
std::function<void()> setting(Screen& screen, Change change) {
    return [&screen, change] {
        RenderSettings settings = screen.graphics().settings();
        change(settings);
        screen.graphics().set(settings);
    };
}

constexpr glm::vec3 LINE_FROM{-1.5f, 0.0f, -2.5f};
constexpr glm::vec3 LINE_TO{4.0f, 0.0f, -12.0f};

// Hands the frame a DebugDraw, as a host with a window does, with a green line along the floor.
class FloorLine : public System {
    public:
        FloorLine()  = default;
        ~FloorLine() override = default;

        FloorLine(const FloorLine& other) = delete;
        FloorLine& operator=(const FloorLine& other) = delete;

        FloorLine(FloorLine && other) = delete;
        FloorLine& operator=(FloorLine && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ctx.debug = &m_draw;
            m_draw.line(LINE_FROM, LINE_TO, glm::vec3(0.0f, 1.0f, 0.0f));
        }

    private:
        DebugDraw m_draw;
};

// The share of the line from @p a to @p b that is green, a pixel at a time. A pixel beside it counts too, as the line may lie between two.
float shareGreen(const Picture& frame, const glm::vec2& a, const glm::vec2& b) {
    const int steps = static_cast<int>(glm::length(b - a));
    int green = 0;
    for (int step = 0; step < steps; ++step) {
        const glm::ivec2 at(glm::mix(a, b, (static_cast<float>(step) + 0.5f) / static_cast<float>(steps)));
        bool found = false;
        for (const glm::ivec2& beside : {glm::ivec2(0), glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1)}) {
            const glm::ivec2 pixel = at + beside;
            const glm::vec3 color  = frame.at(static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
            found = found || color.y > 2.0f * color.x;
        }
        if (found) ++green;
    }
    return static_cast<float>(green) / static_cast<float>(steps);
}

void writeStrip(const std::filesystem::path& path, bool swap) {
    constexpr uint32_t N = 16;
    std::vector<uint8_t> rgb(N * N * N * 3);
    const auto level = [](uint32_t i) { return static_cast<uint8_t>(i * 255 / (N - 1)); };
    for (uint32_t y = 0; y < N; ++y) {
        for (uint32_t x = 0; x < N * N; ++x) {
            const uint32_t r = x % N, g = N - 1 - y, b = x / N;
            uint8_t* texel   = rgb.data() + (static_cast<size_t>(y) * N * N + x) * 3;
            texel[0] = level(swap ? b : r);
            texel[1] = level(g);
            texel[2] = level(swap ? r : b);
        }
    }
    REQUIRE(writeScreenshotFile(path.string(), N * N, N, rgb));
}

void readAsTable(const std::filesystem::path& path) {
    writeText(path.string() + ".import", R"({"filter": "nearest", "mips": false})");
}

double g_glow   = 0.0;  ///< The bloom the last composite added, the mean over its red channel.
GLint  g_levels = 0;    ///< The levels of the bloom chain it read.

void lookAtGlow() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    const auto program = static_cast<GLuint>(current);
    // The composite is the one program that adds the bloom.
    const GLint at = program != 0 ? glGetUniformLocation(program, "u_bloomStrength") : -1;
    if (at < 0) return;
    float strength = 0.0f;
    glGetUniformfv(program, at, &strength);
    GLint unit = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
    glActiveTexture(GL_TEXTURE0 + GLBindings::CompositeTextureSlots::BLOOM);
    GLint chain = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &chain);
    glActiveTexture(static_cast<GLenum>(unit));
    GLint width  = 0;
    GLint height = 0;
    glGetTextureLevelParameteriv(static_cast<GLuint>(chain), 0, GL_TEXTURE_WIDTH, &width);
    glGetTextureLevelParameteriv(static_cast<GLuint>(chain), 0, GL_TEXTURE_HEIGHT, &height);
    glGetTextureParameteriv(static_cast<GLuint>(chain), GL_TEXTURE_IMMUTABLE_LEVELS, &g_levels);
    std::vector<float> texels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    glGetTextureImage(static_cast<GLuint>(chain), 0, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(texels.size() * sizeof(float)), texels.data());
    double sum = 0.0;
    for (size_t i = 0; i < texels.size(); i += 4) sum += texels[i];
    g_glow = strength * sum / static_cast<double>(texels.size() / 4);
}

} // namespace

TEST("a stop more exposure brightens the frame, and Hable draws unlike ACES") {
    Screen screen;
    yard(screen.scene(), screen.resources());

    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.exposure += 1.0f; }),
        setting(screen, [](RenderSettings& s) { s.exposure -= 1.0f; s.tonemap = Tonemap::Hable; }),
    });

    REQUIRE(frames.size() == 3u);
    CHECK(luminance(frames[1].mean()) > 1.15f * luminance(frames[0].mean()));
    CHECK(differing(frames[0], frames[2]) > 0.2f);
}

TEST("bloom draws alike at any exposure: an emitter brighter by as many stops as the frame is exposed less glows as it did, and the other way") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // The emitter alone lights the frame: a black wall fills the view behind it, and the sky is off.
    scene.environment().sky.intensity = 0.0f;
    MaterialAsset black;
    black.type   = MaterialType::Unlit;
    black.albedo = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    place(
        scene,
        shapes.cube,
        screen.resources().add(std::move(black), "test:black"),
        {0.0f, 2.0f, -2.0f},
        {40.0f, 40.0f, 0.2f}
    );
    MaterialAsset glow;
    glow.type     = MaterialType::Unlit;
    glow.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    glow.emission = glm::vec3(20.0f, 16.0f, 6.0f);
    const glm::vec3 emission  = glow.emission;
    const MaterialHandle look = screen.resources().add(std::move(glow), "test:glow");
    place(scene, shapes.sphere, look, {0.0f, 2.0f, 0.0f}, glm::vec3(0.3f));
    const EntityId eye   = addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 2.0f, 0.0f});
    const float authored = screen.graphics().settings().exposure;
    const auto exposedBy = [&](float stops) {
        return [&, stops] {
            screen.resources().edit(look).emission = emission * std::exp2(-stops);
            screen.resources().commit(look);
            setting(screen, [&](RenderSettings& s) { s.exposure = authored + stops; })();
        };
    };

    const std::vector<Picture> frames = screen.shots({
        exposedBy(-6.0f),
        exposedBy(6.0f),
        setting(screen, [](RenderSettings& s) { s.bloom = false; }),
    });

    REQUIRE(frames.size() == 4u);
    CHECK(differing(frames[0], frames[1]) <= SAME_SHARE);
    CHECK(differing(frames[0], frames[2]) <= SAME_SHARE);
    // Beside the emitter, where only its bloom reaches.
    const glm::vec2 glowAt = pixelOf(scene, eye, {0.0f, 2.0f, 0.0f});
    const Rect halo = Rect::around(glowAt + glm::vec2(0.0f, -18.0f), 3);
    CHECK(luminance(frames[0].mean(halo)) > luminance(frames[3].mean(halo)) + SAME_LEVELS);
}

TEST("bloom adds as much glow to a frame at any height: an emitter that fills the view glows alike at half the render scale, its chain a level shorter") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // Every pixel the same, so each level of the chain holds the bright part whole.
    scene.environment().sky.intensity = 0.0f;
    MaterialAsset glow;
    glow.type     = MaterialType::Unlit;
    glow.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    glow.emission = glm::vec3(4.0f);
    place(scene, shapes.cube, screen.resources().add(std::move(glow), "test:glow"), {0.0f, 2.0f, -2.0f}, {40.0f, 40.0f, 0.2f});
    addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 2.0f, 0.0f});

    const DrawHook hook{lookAtGlow};
    double full = 0.0;
    GLint fullLevels = 0;
    screen.shots({
        [&] {
            full       = g_glow;
            fullLevels = g_levels;
            setting(screen, [](RenderSettings& s) { s.renderScale = 0.5f; })();
        },
    });
    std::printf("  glow %.5f over %d levels, %.5f over %d at half the scale\n", full, fullLevels, g_glow, g_levels);
    REQUIRE(full > 0.0);
    REQUIRE(g_levels == fullLevels - 1);
    // Each write of a half-float level rounds by at most one part in 2^11.
    const double rounding = (fullLevels + g_levels) / 2048.0;
    CHECK(std::abs(g_glow - full) <= rounding * full);
}

TEST("a light's glow beside it holds as the light slides along, by whichever texels of bloom's chain it passes") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // The light alone lights the frame: a black wall fills the view behind it, and the sky is off.
    scene.environment().sky.intensity = 0.0f;
    MaterialAsset black;
    black.type   = MaterialType::Unlit;
    black.albedo = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    place(
        scene,
        shapes.cube,
        screen.resources().add(std::move(black), "test:black"),
        {0.0f, 2.0f, -2.0f},
        {40.0f, 40.0f, 0.2f}
    );
    MaterialAsset glow;
    glow.type     = MaterialType::Unlit;
    glow.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    glow.emission = glm::vec3(20.0f);
    const MaterialHandle look = screen.resources().add(std::move(glow), "test:glow");
    const EntityId light = place(scene, shapes.sphere, look, {0.0f, 2.0f, 0.0f}, glm::vec3(0.6f));
    const EntityId eye   = addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 2.0f, 0.0f});
    // Two pixels a step, a texel of the chain's first level, so that this level holds the light alike in every frame.
    constexpr int STEPS = 16;
    const float pixelsPerMeter = pixelOf(scene, eye, {1.0f, 2.0f, 0.0f}).x - pixelOf(scene, eye, {0.0f, 2.0f, 0.0f}).x;
    const auto positionAt = [&](int i) { return glm::vec3(2.0f / pixelsPerMeter * float(i - STEPS / 2), 2.0f, 0.0f); };
    std::vector<std::function<void()>> places;
    for (int i = 0; i <= STEPS; ++i) {
        places.push_back([&, i] { scene.get<Transform>(light).position = positionAt(i); });
    }

    const std::vector<Picture> frames = screen.shots(places);

    float least = 255.0f;
    float most  = 0.0f;
    for (int i = 0; i <= STEPS; ++i) {
        // On a pixel's middle, so that rounding cannot move what is read.
        const glm::vec2 beside = pixelOf(scene, eye, positionAt(i)) + glm::vec2(40.5f, 0.5f);
        const float lit = luminance(frames[size_t(i) + 1].mean(Rect::around(beside, 2)));
        std::printf("  %.1f", lit);
        least = std::min(least, lit);
        most  = std::max(most, lit);
    }
    std::printf("\n");
    CHECK(least > 1.0f);
    CHECK(most < 1.1f * least);
}

TEST("bloom spreads a small light on a wide frame as one glow, which only falls off away from it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    // The second level of a frame 3840 wide, one texel of it bright, added into the first.
    constexpr uint32_t WIDE = 960;
    constexpr uint32_t HIGH = 16;
    std::vector<glm::vec4> light(WIDE * HIGH, glm::vec4(0.0f));
    light[HIGH / 2 * WIDE + WIDE / 2] = glm::vec4(1.0f);
    Vkm::OpenGL::Texture read("test:read", {GL_TEXTURE_2D, GL_RGBA16F, WIDE, HIGH});
    read.upload(0, GL_RGBA, GL_FLOAT, light.data());
    Vkm::OpenGL::Texture added("test:added", {GL_TEXTURE_2D, GL_RGBA16F, 2 * WIDE, 2 * HIGH});
    added.clear(0, GL_RGBA, GL_FLOAT, nullptr);

    Vkm::OpenGL::ComputeShader up("post/bloom/up");
    read.bindSlot(GLBindings::BloomTextureSlots::SOURCE);
    added.bindImage(0, GL_READ_WRITE);
    namespace Groups = GLBindings::ComputeGroups;
    up.dispatch(Groups::covering(2 * WIDE, Groups::IMAGE), Groups::covering(2 * HIGH, Groups::IMAGE));
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);

    std::vector<glm::vec4> glow(size_t(4) * WIDE * HIGH);
    const auto bytes = static_cast<GLsizei>(glow.size() * sizeof(glm::vec4));
    glGetTextureImage(added.id(), 0, GL_RGBA, GL_FLOAT, bytes, glow.data());
    // Right from the light, along its row.
    const glm::vec4* row = &glow[(HIGH + 1) * size_t(2) * WIDE];
    uint32_t rises = 0;
    for (uint32_t x = WIDE + 1; x + 1 < 2 * WIDE; ++x) rises += row[x + 1].x > row[x].x;
    CHECK(row[WIDE + 1].x > 0.0f);
    CHECK(rises == 0u);
}

TEST("a grading strip that swaps red and blue swaps them in the frame, and at strength 0, as the identity, wrongly shaped or compressed changes nothing") {
    const std::filesystem::path root = openCookingProject();
    for (const char* table : {"identity.png", "swap.png", "wide.png"}) readAsTable(root / table);
    writeStrip(root / "identity.png", false);
    writeStrip(root / "swap.png", true);
    // Not a strip of squares: refused with a log line, and the frame goes ungraded.
    REQUIRE(
        writeScreenshotFile((root / "wide.png").string(), 100, 16, std::vector<uint8_t>(100 * 16 * 3, 128))
    );
    // With no settings beside it, the cook compresses a strip and loses its texels, so it is refused too.
    writeStrip(root / "packed.png", true);
    // Any size a texture holds, and none whose square wraps a 32-bit number.
    CHECK(RenderSettings::gradingLutSize(128 * 128, 128) == 128);
    CHECK(RenderSettings::gradingLutSize(0, 1u << 16) == 0);

    Screen screen;
    const Yard seen = yard(screen.scene(), screen.resources());
    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.gradingLut = "identity.png"; }),
        setting(screen, [](RenderSettings& s) { s.gradingLut = "swap.png"; }),
        setting(screen, [](RenderSettings& s) { s.gradingStrength = 0.0f; }),
        setting(screen, [](RenderSettings& s) { s.gradingLut = "wide.png"; s.gradingStrength = 1.0f; }),
        setting(screen, [](RenderSettings& s) { s.gradingLut = "packed.png"; }),
    });

    REQUIRE(frames.size() == 6u);
    const Rect red    = Rect::around(pixelOf(screen.scene(), seen.eye, {-1.6f, 0.5f, 0.5f}), 4);
    const glm::vec3 a = frames[0].mean(red);
    const glm::vec3 b = frames[2].mean(red);
    CHECK(a.x > 2.0f * a.z);
    CHECK_NEAR(b.x, a.z, SAME_LEVELS);
    CHECK_NEAR(b.z, a.x, SAME_LEVELS);
    CHECK(differing(frames[0], frames[1]) <= SAME_SHARE);
    CHECK(differing(frames[0], frames[3]) <= SAME_SHARE);
    CHECK(differing(frames[0], frames[4]) <= SAME_SHARE);
    CHECK(differing(frames[0], frames[5]) <= SAME_SHARE);
    CHECK(countInLog("not a strip of N squares") == 1);
    CHECK(countInLog("is compressed") == 1);
}

TEST("a grading strip its texture holds anew grades the next frame by it, as a strip saved over and cooked again does") {
    const std::filesystem::path root = openCookingProject();
    readAsTable(root / "strip.png");
    writeStrip(root / "strip.png", false);

    Screen screen;
    const Yard seen = yard(screen.scene(), screen.resources());
    const TextureUse use = textureUseOf(RenderSettings{}, "gradingLut");
    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.gradingLut = "strip.png"; }),
        // What the editor's poll does with a file saved over: cooked again, and its texture's value swapped in place.
        [&] {
            saveAgain(root / "strip.png", [&] { writeStrip(root / "strip.png", true); });
            TextureAsset again = readTexture(AssetFolder::project(), "strip.png", use);
            screen.resources().swapValue(screen.resources().findTexture("strip.png", use), again);
        },
    });

    REQUIRE(frames.size() == 3u);
    const Rect red    = Rect::around(pixelOf(screen.scene(), seen.eye, {-1.6f, 0.5f, 0.5f}), 4);
    const glm::vec3 a = frames[1].mean(red);
    const glm::vec3 b = frames[2].mean(red);
    CHECK(differing(frames[0], frames[1]) <= SAME_SHARE);
    CHECK(a.x > 2.0f * a.z);
    CHECK_NEAR(b.x, a.z, SAME_LEVELS);
    CHECK_NEAR(b.z, a.x, SAME_LEVELS);
}

TEST("auto-exposure is off by default, so a dark scene draws dark, and on it draws a dark and a bright scene closer") {
    Screen screen;
    yard(screen.scene(), screen.resources());
    Environment& sky = screen.scene().environment();
    const float noon = sky.sky.sunElevation;
    CHECK(!screen.graphics().settings().autoExposure);

    // A frame under way, then one after each change: once the bakes rest, as readiness does not wait for the sky's light to follow a sun, and ADAPT frames more for the exposure.
    constexpr int ADAPT = 40;
    constexpr int MOST  = 3000;  // The most frames a change is given to show; it only stops a hang.
    const std::vector<std::function<void()>> changes{
        [&] { sky.sky.sunElevation = -20.0f; },
        setting(screen, [](RenderSettings& s) { s.autoExposure = true; }),
        [&] { sky.sky.sunElevation = noon; },
    };
    std::vector<Picture> frames;
    int rested = 0;  // Frames the bakes have rested since the last change.
    screen.play(UNDER_WAY + static_cast<int>(changes.size()) * MOST, [&](int frame) {
        rested = screen.gl().bakesRest() ? rested + 1 : 0;
        if (frame < UNDER_WAY || (!frames.empty() && rested < ADAPT)) return;
        frames.push_back(screen.picture());
        if (frames.size() > changes.size()) {
            screen.finish();
            return;
        }
        changes[frames.size() - 1]();
        rested = 0;
        screen.freezeUntilReady();
    }, 16);

    REQUIRE(frames.size() == 4u);
    const float bright      = luminance(frames[0].mean()), dark = luminance(frames[1].mean());
    const float darkAdapted = luminance(frames[2].mean()), brightAdapted = luminance(frames[3].mean());
    std::printf(
        "  bright %.1f, dark %.1f; adapted: dark %.1f, bright %.1f\n",
        bright,
        dark,
        darkAdapted,
        brightAdapted
    );
    CHECK(dark < 0.25f * bright);
    CHECK(darkAdapted > 2.0f * dark);
    CHECK(brightAdapted / darkAdapted < 0.5f * bright / dark);
}

TEST("the GPU's histogram bins a luminance where Exposure reads the bin: each bin's center, both ends and no number") {
    // A bin that the GPU and the CPU read apart moves the exposure by a bin's stops.
    const Probes probes;
    std::vector<glm::vec4> rows;
    for (int bin = 1; bin < Exposure::BINS; ++bin) {
        rows.emplace_back(std::exp2(Exposure::binCenter(bin)), 0.0f, 0.0f, 0.0f);
    }
    const float ends[] = {
        0.0f,
        -1.0f,
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        std::exp2(Exposure::MIN_LOG - 1.0f),
        std::exp2(Exposure::MIN_LOG + 0.01f),
        std::exp2(Exposure::MAX_LOG - 0.01f),
        std::exp2(Exposure::MAX_LOG + 1.0f),
    };
    for (const float brightness : ends) rows.emplace_back(brightness, 0.0f, 0.0f, 0.0f);
    rows.resize((rows.size() + 63) / 64 * 64, glm::vec4(0.0f));
    const std::vector<glm::vec4> read = probes.run("exposure_bins", rows);

    int apart = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const float brightness = rows[i].x;
        const int cpu = brightness > 0.0f ? Exposure::binOf(std::log2(brightness)) : 0;
        apart += static_cast<int>(read[i].y) != cpu ? 1 : 0;
    }
    std::printf("  %d of %zu luminances binned apart\n", apart, rows.size());
    CHECK(apart == 0);
}

TEST("each debug view draws unlike the picture and unlike every other") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    // Something for each view to show: a metal, an emitter, a lamp and fog.
    const Shapes shapes(screen.resources());
    place(
        scene,
        shapes.sphere,
        material(screen.resources(), "test:metal", {0.9f, 0.8f, 0.6f}, 0.2f, 1.0f),
        {-0.8f, 1.4f, 0.5f},
        glm::vec3(0.6f)
    );
    MaterialAsset glow;
    glow.albedo   = glm::vec4(0.1f, 0.1f, 0.1f, 1.0f);
    glow.emission = glm::vec3(8.0f, 6.0f, 2.0f);
    place(
        scene,
        shapes.sphere,
        screen.resources().add(std::move(glow), "test:glow"),
        {0.8f, 1.4f, 0.5f},
        glm::vec3(0.4f)
    );
    addLamp(scene, {0.0f, 1.0f, 1.5f}, {0.4f, 1.0f, 0.4f}, 20.0f, 4.0f);
    scene.environment().fog.enabled = true;

    std::vector<std::function<void()>> views;
    for (int mode = 1; mode < static_cast<int>(RenderMode::Count); ++mode) {
        views.push_back([&screen, mode] { screen.chrome().display.mode = static_cast<RenderMode>(mode); });
    }
    const std::vector<Picture> frames = screen.shots(views, 2);

    REQUIRE(frames.size() == static_cast<size_t>(RenderMode::Count));
    for (size_t i = 0; i < frames.size(); ++i) {
        for (size_t j = i + 1; j < frames.size(); ++j) {
            const float apart = differing(frames[i], frames[j]);
            if (apart < 0.01f) std::printf("  views %zu and %zu draw alike\n", i, j);
            CHECK(apart >= 0.01f);
        }
    }
}

TEST("the grid shows on the ground of a new scene, and on a dark and a light floor that lie in its plane") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& resources = screen.resources();
    const Shapes shapes(resources);
    const MaterialHandle dark  = material(resources, "test:dark", glm::vec3(0.04f), 0.9f);
    const MaterialHandle light = material(resources, "test:light", glm::vec3(0.8f), 0.9f);
    const EntityId floor = addFloor(scene, shapes, dark);
    addSun(scene);
    addEye(scene, {0.0f, 1.6f, 4.0f}, {0.0f, 0.0f, 0.0f});

    const auto grid = [&](bool on) {
        screen.chrome().display.gridAxisX = on;
        screen.chrome().display.gridAxisZ = on;
    };
    const std::vector<Picture> frames = screen.shots({
        [&] { grid(true); },
        [&] {
            grid(false);
            scene.get<Mesh>(floor).material = light;
        },
        [&] { grid(true); },
        // Without a floor it lies on the sky's ground, as in a new scene.
        [&] {
            grid(false);
            scene.destroyEntity(floor);
        },
        [&] { grid(true); },
    });
    REQUIRE(frames.size() == 6u);
    // Before the eye and past the X axis's line, each at the left of the Z axis's.
    const Rect here{WIDTH / 20, HEIGHT * 6 / 10, WIDTH * 45 / 100, HEIGHT};
    const Rect there{WIDTH / 20, HEIGHT / 3, WIDTH * 45 / 100, HEIGHT * 45 / 100};
    for (size_t ground = 0; ground < frames.size(); ground += 2) {
        for (const Rect& part : {here, there}) {
            const float shown = differing(frames[ground], frames[ground + 1], SAME_LEVELS, part);
            std::printf("  ground %zu: %.4f\n", ground / 2, shown);
            CHECK(shown > SAME_SHARE);
        }
    }
}

TEST("half the render scale draws close to the full frame, and the UI at full size") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    openProject();
    loadFonts(screen.resources(), {});
    const EntityId canvas = UI::canvas(scene, "test:hud");
    UIElement corner;
    corner.anchor   = {0.0f, 0.0f};
    corner.pivot    = {0.0f, 0.0f};
    corner.position = {40.0f, 40.0f};
    corner.size     = {400.0f, 120.0f};
    const EntityId panel = UI::panel(scene, canvas, corner, glm::vec4(0.1f, 0.1f, 0.1f, 1.0f));
    UIElement words;
    words.size = {380.0f, 100.0f};
    UI::text(scene, panel, words, "Scale");

    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.renderScale = 0.5f; }),
    });

    REQUIRE(frames.size() == 2u);
    // The canvas is laid out at 1080 rows, so the panel is 80 by 24 pixels at the frame's top left.
    const Rect hud{0, 0, 96, 36};
    const Rect world{0, 60, WIDTH, HEIGHT};
    std::printf(
        "  UI apart %.4f; world apart %.4f, by %.2f levels\n",
        differing(frames[0], frames[1], SAME_LEVELS, hud),
        differing(frames[0], frames[1], SAME_LEVELS, world),
        meanApart(frames[0], frames[1], world)
    );
    CHECK(differing(frames[0], frames[1], SAME_LEVELS, hud) < 0.002f);
    CHECK(differing(frames[0], frames[1], SAME_LEVELS, world) > 0.01f);
    CHECK(meanApart(frames[0], frames[1], world) < 4.0f);
}

TEST("a debug line that lies on the floor is whole at any render scale") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    MaterialAsset dark;
    dark.albedo    = glm::vec4(0.1f, 0.05f, 0.05f, 1.0f);
    dark.roughness = 0.9f;
    addFloor(scene, shapes, r.add(std::move(dark), "test:dark"));
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 1.7f, 0.0f}, {0.0f, 0.7f, -8.0f});
    screen.game().engine().addSystem<FloorLine>(SystemStage::Simulation);

    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.renderScale = 0.67f; }),
        setting(screen, [](RenderSettings& s) { s.renderScale = RenderSettings::MIN_RENDER_SCALE; }),
    });

    REQUIRE(frames.size() == 3u);
    for (const Picture& frame : frames) {
        CHECK(shareGreen(frame, pixelOf(scene, eye, LINE_FROM), pixelOf(scene, eye, LINE_TO)) == 1.0f);
    }
}

TEST("with no active camera the game's UI is drawn over black, with no sky behind it, and the world again once there is one") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = yard(scene, screen.resources()).eye;
    const UIElement foot = UIElement::at({0.0f, 1.0f}, {0.0f, 0.0f}, {4000.0f, 270.0f});
    UI::panel(scene, UI::canvas(scene, "test:hud"), foot, glm::vec4(1.0f));
    const auto look = [&scene, eye](bool active) {
        return [&scene, eye, active] { scene.get<Camera>(eye).active = active; };
    };

    const std::vector<Picture> frames = screen.shots({look(false), look(true)});

    REQUIRE(frames.size() == 3u);
    // The canvas is laid out at 1080 rows, so the panel is the frame's last quarter.
    const Rect hud{0, HEIGHT * 3 / 4, WIDTH, HEIGHT};
    const Rect world{0, 0, WIDTH, HEIGHT * 3 / 4};
    std::printf(
        "  the world's part %.2f levels, %.2f without a camera, the UI's %.2f\n",
        luminance(frames[0].mean(world)),
        luminance(frames[1].mean(world)),
        luminance(frames[1].mean(hud))
    );
    REQUIRE(luminance(frames[0].mean(world)) > 1.0f);
    CHECK(luminance(frames[1].mean(world)) == 0.0f);
    CHECK(differing(frames[0], frames[1], SAME_LEVELS, hud) < SAME_SHARE);
    CHECK(differing(frames[0], frames[2]) < SAME_SHARE);
}

TEST("reflections traced at half resolution draw close to full") {
    Screen screen;
    const Yard seen = yard(screen.scene(), screen.resources(), 0.05f, glm::vec3(0.05f));

    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.ssrHalfResolution = true; }),
        setting(screen, [](RenderSettings& s) { s.ssr = false; }),
    });

    REQUIRE(frames.size() == 3u);
    // The polished floor in front of each box, where it is mirrored.
    float half = 0.0f, none = 0.0f;
    for (const float x : {-1.6f, 1.6f}) {
        const Rect mirrored = Rect::around(pixelOf(screen.scene(), seen.eye, {x, 0.0f, 0.9f}), 6);
        half += meanApart(frames[0], frames[1], mirrored) / 2.0f;
        none += meanApart(frames[0], frames[2], mirrored) / 2.0f;
    }
    std::printf("  half resolution %.2f levels from full, none %.2f\n", half, none);
    CHECK(none > 10.0f);
    CHECK(half < 0.25f * none);
}

TEST("a quality tier draws what it sets: Performance without bloom, ambient occlusion and reflections, Max with them") {
    Screen screen;
    Scene& scene    = screen.scene();
    const Yard seen = yard(scene, screen.resources(), 0.05f);
    const Shapes shapes(screen.resources());
    MaterialAsset glow;
    glow.albedo   = glm::vec4(0.1f, 0.1f, 0.1f, 1.0f);
    glow.emission = glm::vec3(20.0f, 16.0f, 6.0f);
    place(
        scene,
        shapes.sphere,
        screen.resources().add(std::move(glow), "test:glow"),
        {0.0f, 1.6f, 0.0f},
        glm::vec3(0.3f)
    );

    // The ambient occlusion each tier draws, as its debug view shows it.
    const auto occlusion = [&] { screen.chrome().display.mode = RenderMode::AmbientOcclusion; };
    const auto picture   = [&] { screen.chrome().display.mode = RenderMode::Lit; };
    const std::vector<Picture> frames = screen.shots({
        [&] { screen.game().engine().player().setQuality(GraphicsPreset::Max); },
        occlusion,
        [&] { picture(); screen.game().engine().player().setQuality(GraphicsPreset::Performance); },
        occlusion,
    });

    REQUIRE(frames.size() == 5u);
    const Picture& max = frames[1];
    const Picture& low = frames[3];
    // Beside the emitter, where only its bloom reaches.
    const glm::vec2 glowAt = pixelOf(scene, seen.eye, {0.0f, 1.6f, 0.0f});
    const Rect halo = Rect::around(glowAt + glm::vec2(0.0f, -18.0f), 3);
    // The floor in front of the red box, which mirrors it.
    const Rect mirrored = Rect::around(pixelOf(scene, seen.eye, {-1.6f, 0.0f, 0.9f}), 4);
    // Where the floor meets the sphere, which ambient occlusion darkens.
    const Rect contact = Rect::around(pixelOf(scene, seen.eye, {0.0f, 0.0f, 0.45f}), 3);
    std::printf(
        "  halo %.1f / %.1f, mirrored red %.1f / %.1f, occlusion %.1f / %.1f\n",
        luminance(max.mean(halo)),
        luminance(low.mean(halo)),
        max.mean(mirrored).x - max.mean(mirrored).y,
        low.mean(mirrored).x - low.mean(mirrored).y,
        luminance(frames[2].mean(contact)),
        luminance(frames[4].mean(contact))
    );
    CHECK(luminance(max.mean(halo)) > luminance(low.mean(halo)) + 8.0f);
    CHECK(max.mean(mirrored).x - max.mean(mirrored).y > low.mean(mirrored).x - low.mean(mirrored).y + 8.0f);
    CHECK(luminance(frames[2].mean(contact)) < luminance(frames[4].mean(contact)) - 20.0f);
}

TEST("4x MSAA smooths a shape's edges and leaves its faces as they were") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // A white slab, turned so its edges run across the pixels, against the dark night sky.
    scene.environment().sky.sunElevation = -30.0f;
    MaterialAsset white;
    white.type   = MaterialType::Unlit;
    white.albedo = glm::vec4(1.0f);
    const glm::quat turned = glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    place(
        scene,
        shapes.cube,
        screen.resources().add(std::move(white), "test:white"),
        {0.0f, 2.0f, 0.0f},
        {2.0f, 2.0f, 0.2f},
        turned
    );
    const EntityId eye = addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 2.0f, 0.0f});
    RenderSettings plain;
    plain.bloom       = false;
    plain.msaaSamples = 1;
    screen.graphics().setProject(plain);

    const std::vector<Picture> frames = screen.shots({
        setting(screen, [](RenderSettings& s) { s.msaaSamples = 4; }),
    });

    REQUIRE(frames.size() == 2u);
    // Pixels part slab, part sky: few without MSAA, and along every edge with it.
    const Rect around = Rect::around(pixelOf(scene, eye, {0.0f, 2.0f, 0.0f}), 90);
    const auto partial = [&](const Picture& p) {
        int found = 0;
        for (uint32_t y = around.y0; y < around.y1; ++y) {
            for (uint32_t x = around.x0; x < around.x1; ++x) {
                const float here = luminance(p.at(x, y));
                found += here > 40.0f && here < 200.0f;
            }
        }
        return found;
    };
    std::printf("  partial pixels %d without, %d with\n", partial(frames[0]), partial(frames[1]));
    CHECK(partial(frames[1]) > 3 * partial(frames[0]));
    CHECK(partial(frames[1]) > 100);
    CHECK(differing(
        frames[0],
        frames[1],
        4,
        Rect::around(pixelOf(scene, eye, {0.0f, 2.0f, 0.1f}), 10)
    ) < 0.01f);
}

TEST("an orthographic camera draws a near and a far box the same size, and a perspective one does not") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    addFloor(scene, shapes, material(screen.resources(), "test:floor", {0.5f, 0.5f, 0.5f}));
    place(scene, shapes.cube, material(screen.resources(), "test:red", {0.9f, 0.05f, 0.05f}), {-1.5f, 1.0f, 2.0f});
    place(scene, shapes.cube, material(screen.resources(), "test:green", {0.05f, 0.8f, 0.05f}), {1.5f, 1.0f, -6.0f});
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 1.0f, 8.0f}, {0.0f, 1.0f, 0.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] {
            Camera& lens = scene.get<Camera>(eye);
            lens.projection  = ProjectionType::Orthographic;
            lens.orthoHeight = 3.0f;
        },
    });

    REQUIRE(frames.size() == 2u);
    // Each box's width along its row, in pixels of its own color.
    const auto width = [](const Picture& p, bool red) {
        int most = 0;
        for (uint32_t y = 0; y < p.height; ++y) {
            int run = 0;
            for (uint32_t x = 0; x < p.width; ++x) {
                const glm::vec3 c = p.at(x, y);
                run += red ? (c.x > 2.0f * c.z && c.x > 2.0f * c.y) : (c.y > 1.4f * c.x && c.y > 1.4f * c.z);
            }
            most = std::max(most, run);
        }
        return most;
    };
    std::printf(
        "  perspective: %d and %d; orthographic: %d and %d\n",
        width(frames[0], true),
        width(frames[0], false),
        width(frames[1], true),
        width(frames[1], false)
    );
    CHECK(width(frames[0], true) > width(frames[0], false) + 10);
    CHECK(width(frames[1], true) > 10);
    CHECK(std::abs(width(frames[1], true) - width(frames[1], false)) <= 2);
}

TEST("two walls a centimeter apart a kilometer away draw the nearer whole") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // Their faces toward the eye 1 km out, the green one's 1 cm behind the red one's.
    place(
        scene,
        shapes.cube,
        material(screen.resources(), "test:red", {0.9f, 0.05f, 0.05f}, 1.0f),
        {0.0f, 0.0f, -1000.5f},
        {400.0f, 400.0f, 1.0f}
    );
    place(
        scene,
        shapes.cube,
        material(screen.resources(), "test:green", {0.05f, 0.9f, 0.05f}, 1.0f),
        {0.0f, 0.0f, -1000.51f},
        {400.0f, 400.0f, 1.0f}
    );
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
    scene.get<Camera>(eye).zFar = 5000.0f;

    const Picture frame = screen.shot();

    // The walls' middle, well inside their edges.
    const Rect wall = Rect::around({WIDTH / 2.0f, HEIGHT / 2.0f}, 24);
    int green = 0, red = 0;
    for (uint32_t y = wall.y0; y < wall.y1; ++y) {
        for (uint32_t x = wall.x0; x < wall.x1; ++x) {
            const glm::vec3 c = frame.at(x, y);
            green += c.y > c.x;
            red   += c.x > 2.0f * c.y;
        }
    }
    std::printf("  red %d, green %d\n", red, green);
    CHECK(red == 49 * 49);
    CHECK(green == 0);
}

TEST("ambient occlusion switched back on is worked out that frame, not read from before it was off") {
    // A thousand frames a second, the eye still: the pass is worked out on one frame in five.
    Screen screen(1000);
    Scene& scene    = screen.scene();
    const Yard seen = yard(scene, screen.resources());
    screen.chrome().display.mode = RenderMode::AmbientOcclusion;
    const glm::vec3 places[] = {{0.0f, 0.5f, 0.0f}, {0.0f, 0.5f, 1.5f}};
    const auto contact = [&](int place) {
        return Rect::around(pixelOf(scene, seen.eye, places[place] + glm::vec3(0.0f, -0.5f, 0.45f)), 2);
    };
    const auto gtao = [&](bool on) {
        RenderSettings settings = screen.graphics().settings();
        settings.gtao = on;
        screen.graphics().set(settings);
    };

    // A quarter second a frame until under way; then, five times, each at another frame of the pass's five: off, the sphere moved, on, and that frame looked at.
    int place = 0, checks = 0, stale = 0;
    screen.play(UNDER_WAY + 5 * 8, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after < 0) {
            screen.game().clock().requestStep(249);
            return;
        }
        const int round = after / 8, step = after % 8;
        if (step == 0) gtao(false);
        if (step == 1) {
            place = 1 - place;
            scene.get<Transform>(seen.sphere).position = places[place];
        }
        if (step == 2 + round) gtao(true);
        if (step == 3 + round) {
            const Picture p = screen.picture();
            ++checks;
            stale += luminance(p.mean(contact(place))) >= luminance(p.mean(contact(1 - place)));
        }
    });

    CHECK(checks == 5);
    CHECK(stale == 0);
}

TEST("a world replaced in place has its own ambient occlusion from its first frame, not the last world's") {
    // A thousand frames a second, the eye still: the pass is worked out on one frame in five.
    Screen screen(1000);
    Scene& scene = screen.scene();
    Yard seen    = yard(scene, screen.resources());
    screen.chrome().display.mode = RenderMode::AmbientOcclusion;
    const glm::vec3 places[] = {{0.0f, 0.5f, 0.0f}, {0.0f, 0.5f, 1.5f}};
    const auto contact = [&](int place) {
        return Rect::around(pixelOf(scene, seen.eye, places[place] + glm::vec3(0.0f, -0.5f, 0.45f)), 2);
    };

    // A quarter second a frame until under way; then, five times, each at another frame of the pass's five: the world replaced by one with the sphere moved, and its first frame looked at.
    int place = 0, checks = 0, stale = 0;
    screen.play(UNDER_WAY + 5 * 8, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after < 0) {
            screen.game().clock().requestStep(249);
            return;
        }
        const int round = after / 8, step = after % 8;
        if (step == round) {
            place = 1 - place;
            scene.clear();
            seen = yard(scene, screen.resources());
            scene.get<Transform>(seen.sphere).position = places[place];
        }
        if (step == round + 1) {
            const Picture p = screen.picture();
            ++checks;
            stale += luminance(p.mean(contact(place))) >= luminance(p.mean(contact(1 - place)));
        }
    });

    CHECK(checks == 5);
    CHECK(stale == 0);
}

TEST("a terrain's layers take the anisotropy a player sets, as a texture does") {
    Screen screen;
    if (screen.backend().maxAnisotropy() < 16u) skip("the driver filters at less than 16x");
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();

    // Flat land of one striped layer, seen at a slant, where anisotropy keeps the far stripes apart.
    const auto stripe = [](uint32_t x, uint32_t) {
        return glm::vec4(glm::vec3(static_cast<float>((x / 4) % 2)), 1.0f);
    };
    MaterialAsset striped;
    striped.albedoTexture = texture(r, "test:stripes", 64, TextureUsage::Color, stripe);
    TerrainAsset land;
    land.resolution = TerrainAsset::MIN_RESOLUTION;
    land.size       = 64.0f;
    land.heights.assign(static_cast<size_t>(land.resolution) * land.resolution, 0.0f);
    land.weights.assign(land.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t v = 0; v < land.heights.size(); ++v) land.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
    land.layers[0] = r.add(std::move(striped), "test:striped");
    const EntityId ground = scene.createEntity();
    scene.add(ground, Transform{});
    Terrain terrain;
    terrain.terrain = r.add(std::move(land), "test:flat");
    scene.add(ground, terrain);
    addEye(scene, {0.0f, 0.6f, 30.0f}, {0.0f, 0.0f, -30.0f});

    const auto anisotropy = [](uint32_t degree) {
        return [degree](RenderSettings& settings) { settings.textureAnisotropy = degree; };
    };
    const std::vector<Picture> frames = screen.shots({
        setting(screen, anisotropy(1)),
        setting(screen, anisotropy(16)),
    }, 8);
    REQUIRE(frames.size() == 3u);
    std::printf("  %.3f of the frame apart between 1x and 16x\n", differing(frames[1], frames[2]));
    CHECK(differing(frames[1], frames[2]) > 0.01f);
}

TEST("a fog a game sets to scatter wholly forward draws as the most forward it can, not as a fault") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    addLamp(scene, {0.0f, 1.0f, 1.5f}, {0.4f, 1.0f, 0.4f}, 20.0f, 4.0f);
    scene.environment().fog.enabled = true;
    const auto forward = [&scene](float g) {
        return [&scene, g] { scene.environment().fog.anisotropy = g; };
    };
    const std::vector<Picture> frames = screen.shots(
        {forward(FogSettings::MAX_ANISOTROPY), forward(1.0f)},
        2
    );
    REQUIRE(frames.size() == 3u);
    CHECK(differing(frames[1], frames[2]) < 0.001f);
}
