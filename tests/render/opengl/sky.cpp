// The sky: an image sky's light and backdrop, the procedural sky's air, and the bakes of both.

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <utility>
#include <vector>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "core/clock.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/weather/clouds.h"
#include "ecs/settings/environment.h"
#include "gl_screen_triangle.h"
#include "offline/capture/gl_cube_convolver.h"
#include "offline/gl_air_baker.h"
#include "offline/gl_clouds.h"
#include "offline/gl_ibl_baker.h"
#include "offline/gl_sky.h"
#include "resource/asset/texture_params.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_ibl.h"
#include "system/loading/loading_system.h"
#include "system/sky/atmosphere.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/workers.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

void writeSky(const std::filesystem::path& path, const glm::vec3& color) {
    constexpr int W = 64, H = 32;
    std::ofstream out(path, std::ios::binary);
    out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << H << " +X " << W << "\n";
    int exponent = 0;
    const float most  = std::max({color.x, color.y, color.z});
    const float scale = std::frexp(most, &exponent) * 256.0f / most;
    const uint8_t texel[4] = {static_cast<uint8_t>(color.x * scale), static_cast<uint8_t>(color.y * scale),
                              static_cast<uint8_t>(color.z * scale), static_cast<uint8_t>(exponent + 128)};
    for (int i = 0; i < W * H; ++i) out.write(reinterpret_cast<const char*>(texel), 4);
}

class ConvolvedSky final : public GLCubeConvolver::Target {
    public:
        static constexpr int ENV  = 256;  ///< The source cube's face, in texels.
        static constexpr int OUT  = 16;   ///< The face of the irradiance and of the prefilter's sharpest level, in texels.
        static constexpr int MIPS = 5;    ///< The prefilter's levels.

        static constexpr uint32_t ENV_MIPS = mipChainLength(ENV, ENV);  ///< The source's whole chain, as the backend's.

        ConvolvedSky(GLCubeConvolver& convolver, bool hemisphere)
            : m_env("sky_env", cube(GL_RGBA16F, ENV, ENV_MIPS), GLIBL::cubeSampling(ENV_MIPS))
            , m_irradiance("sky_irradiance", cube(GL_RGBA32F, OUT, 1))
            , m_prefilter("sky_prefilter", cube(GL_RGBA32F, OUT, MIPS))
        {
            std::vector<float> faces;
            faces.reserve(static_cast<size_t>(6) * ENV * ENV * 4);
            for (int f = 0; f < 6; ++f) {
                for (int y = 0; y < ENV; ++y) {
                    for (int x = 0; x < ENV; ++x) {
                        const float s     = 2.0f * (static_cast<float>(x) + 0.5f) / ENV - 1.0f;
                        const float t     = 2.0f * (static_cast<float>(y) + 0.5f) / ENV - 1.0f;
                        const float shade = !hemisphere || direction(f, s, t).y > 0.0f ? 1.0f : 0.0f;
                        faces.insert(faces.end(), {shade, shade, shade, 1.0f});
                    }
                }
            }
            m_env.upload(0, GL_RGBA, GL_FLOAT, faces.data());

            m_fbo.bind();
            for (const GLCubeConvolver::Step& step : GLCubeConvolver::slices(OUT, MIPS)) {
                convolver.run(step, *this);
            }
            Vkm::OpenGL::FrameBuffer().bind();
        }

        ~ConvolvedSky() override = default;

        ConvolvedSky(const ConvolvedSky& other) = delete;
        ConvolvedSky& operator=(const ConvolvedSky& other) = delete;

        ConvolvedSky(ConvolvedSky && other) = delete;
        ConvolvedSky& operator=(ConvolvedSky && other) = delete;

    public:
        void attachSourceFace(int face) override { attach(m_env, 0, face, ENV); }
        void makeSourceMips() override { m_env.generateMipmaps(); }
        void bindSource() override { m_env.bindSlot(GLBindings::BakeTextureSlots::SOURCE); }
        void attachIrradiance(int face) override { attach(m_irradiance, 0, face, OUT); }
        void attachPrefilter(int face, int mip) override { attach(m_prefilter, mip, face, OUT >> mip); }

        float irradiance(int face) const { return middle(m_irradiance, 0, face); }

        float roughest(int face) const { return middle(m_prefilter, MIPS - 1, face); }

    private:
        static Vkm::OpenGL::TextureShape cube(GLenum format, int size, uint32_t levels) {
            const auto edge = static_cast<uint32_t>(size);
            return {GL_TEXTURE_CUBE_MAP, format, edge, edge, 1, levels};
        }

        // GL's face order: +X -X +Y -Y +Z -Z.
        static glm::vec3 direction(int face, float s, float t) {
            switch (face) {
                case 0:  return {1.0f, -t, -s};
                case 1:  return {-1.0f, -t, s};
                case 2:  return {s, 1.0f, t};
                case 3:  return {s, -1.0f, -t};
                case 4:  return {s, -t, 1.0f};
                default: return {-s, -t, -1.0f};
            }
        }

        static float middle(const Vkm::OpenGL::Texture& cube, uint32_t level, int face) {
            const std::vector<float> texels = readTexels(cube, level, static_cast<uint32_t>(face), 4);
            const uint32_t size = cube.width(level);
            if (size == 1) return texels[0];
            float sum = 0.0f;
            for (uint32_t y = size / 2 - 1; y <= size / 2; ++y) {
                for (uint32_t x = size / 2 - 1; x <= size / 2; ++x) {
                    sum += texels[(static_cast<size_t>(y) * size + x) * 4];
                }
            }
            return 0.25f * sum;
        }

        void attach(const Vkm::OpenGL::Texture& cube, uint32_t level, int face, int size) {
            m_fbo.attachLayer(GL_COLOR_ATTACHMENT0, cube, level, static_cast<uint32_t>(face));
            Vkm::OpenGL::setViewport(0, 0, size, size);
        }

    private:
        Vkm::OpenGL::Texture     m_env;
        Vkm::OpenGL::Texture     m_irradiance;
        Vkm::OpenGL::Texture     m_prefilter;
        Vkm::OpenGL::FrameBuffer m_fbo{"sky_convolution"};
};

// The level @p level of the cube bound at unit 0, all its faces, which are @p edge texels wide there.
std::vector<float> boundCube(int edge, int level = 0) {
    GLint bound = 0;
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &bound);
    std::vector<float> texels(static_cast<size_t>(6 * 4 * edge * edge));
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);
    glGetTextureImage(static_cast<GLuint>(bound), level, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(texels.size() * sizeof(float)), texels.data());
    return texels;
}

} // namespace

TEST("a sky image lights a world once it is read: the old sky stays until then, and a world that arrives stays covered") {
    const std::filesystem::path root = openCookingProject();
    writeSky(root / "warm.hdr", {0.5f, 0.2f, 0.05f});
    writeSky(root / "cool.hdr", {0.05f, 0.2f, 0.5f});
    writeSky(root / "dusk.hdr", {0.5f, 0.2f, 0.05f});

    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    const Shapes shapes(screen.resources());
    const MaterialHandle white = material(screen.resources(), "test:white", glm::vec3(0.9f), 0.5f);
    EntityId eye;
    const auto build = [&](const char* sky) {
        scene.environment().sky.procedural = false;
        scene.environment().sky.hdrPath    = sky;
        place(scene, shapes.sphere, white, glm::vec3(0.0f), glm::vec3(2.0f));
        eye = addEye(scene, {0.0f, 0.0f, 4.0f}, {0.0f, 0.0f, 0.0f});
    };
    build("warm.hdr");

    // Each image is named with every worker held, so none is read before they are let go: the cool one in play, then the dusk one by a world that arrives.
    constexpr int ARRIVES = UNDER_WAY + 2;
    constexpr int HELD    = 32;
    constexpr int MOST    = 3000;  // The most frames the world is given to show once its image can be read; it only stops a hang.
    std::optional<HeldWorkers> held;
    Picture named, landed, shown;
    bool pending = false;
    int coveredHeld = 0;
    int shownAt     = 0;
    double faded = 0.0;  // Seconds played since it showed.
    SceneChange& change = screen.game().engine().sceneChange();
    screen.play(ARRIVES + HELD + MOST, [&](int frame) {
        if (frame == UNDER_WAY) {
            held.emplace();
            scene.environment().sky.hdrPath = "cool.hdr";
        }
        if (frame == UNDER_WAY + 1) {
            named   = screen.picture();
            pending = assetsLoading(screen.resources()) > 0;
            held.reset();
            screen.freezeUntilReady();
        }
        const int after = frame - ARRIVES;
        if (after == 0) {
            landed = screen.picture();
            held.emplace();
            scene.clear();
            change.coverUntilReady();
            build("dusk.hdr");
        }
        if (after >= 1 && after <= HELD) coveredHeld += change.arrival().waiting() ? 1 : 0;
        if (after == HELD) held.reset();
        if (after > HELD && shownAt == 0 && !change.arrival().waiting()) shownAt = after;
        // Taken once the screen has faded from it.
        if (shownAt == 0 || after == shownAt) return;
        faded += screen.game().clock().deltaTime();
        if (faded < LoadingSystem::FADE_SECONDS) return;
        shown = screen.picture();
        screen.finish();
    }, 16);

    const Rect ball = Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10);
    const Rect sky{0, 0, 40, 40};
    CHECK(pending);
    CHECK(coveredHeld == HELD);
    REQUIRE(shownAt > 0);
    for (const Rect& where : {ball, sky}) {
        CHECK(named.mean(where).x > 1.5f * named.mean(where).z + 10.0f);
        CHECK(landed.mean(where).z > 1.5f * landed.mean(where).x + 10.0f);
        CHECK(shown.mean(where).x > 1.5f * shown.mean(where).z + 10.0f);
    }
}

TEST("the sky's transmittance table holds the sunlight's transmittance within what a column of it spans, the sun at the horizon and over it") {
    // The sky's table and the CPU's sunlight integrate one atmosphere; a term in only one shows as a sky and a sun that disagree on the time of day.
    const Probes probes;
    GLAirBaker   air;
    GLAtmosphere atmosphere;
    Environment  env;
    air.bake(atmosphere, Atmosphere::coefficients(env.sky));
    atmosphere.bindTransmittance(GLBindings::BakeTextureSlots::TRANSMITTANCE);

    // The elevations first, then the sun overhead, which the CPU's transmittance is relative to.
    const float elevations[] = {-0.3f, 0.0f, 1.0f, 4.0f, 10.0f, 30.0f, 60.0f};
    std::vector<glm::vec4> rows(64, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
    for (size_t i = 0; i < std::size(elevations); ++i) rows[i].x = std::sin(glm::radians(elevations[i]));
    const std::vector<glm::vec4> read = probes.run("sky_transmittance", rows);
    const glm::vec3 overhead(read.back());

    // The columns hold paths to the top of the air, in even steps of their length (transmittanceUnit, shaders/opengl/include/atmosphere.glsl).
    using namespace Atmosphere;
    const double top2    = double(TOP_RADIUS) * TOP_RADIUS;
    const double eye     = double(PLANET_RADIUS) + EYE_ALTITUDE;
    const double longest = std::sqrt(eye * eye - double(PLANET_RADIUS) * PLANET_RADIUS) + std::sqrt(top2 - double(PLANET_RADIUS) * PLANET_RADIUS);
    const double column  = (longest - (TOP_RADIUS - eye)) / (GLAtmosphere::TRANSMITTANCE_WIDTH - 1);
    const auto sunAlong = [&](double path) {
        const double length = std::clamp(path, TOP_RADIUS - eye, longest);
        return sunTransmittance(coefficients(env.sky), static_cast<float>((top2 - eye * eye - length * length) / (2.0 * eye * length)));
    };
    for (size_t i = 0; i < std::size(elevations); ++i) {
        const double sine     = rows[i].x;
        const double path     = std::sqrt(eye * eye * (sine * sine - 1.0) + top2) - eye * sine;
        const glm::vec3 baked = glm::vec3(read[i]) / overhead;
        const glm::vec3 cpu   = sunTransmittance(coefficients(env.sky), rows[i].x);
        const glm::vec3 span  = sunAlong(path - column) - sunAlong(path + column);
        std::printf(
            "  %4.1f degrees: baked %.3f %.3f %.3f, the CPU's %.3f %.3f %.3f\n",
            elevations[i],
            baked.x,
            baked.y,
            baked.z,
            cpu.x,
            cpu.y,
            cpu.z
        );
        std::printf("    a column either way spans %.4f %.4f %.4f\n", span.x, span.y, span.z);
        for (int c = 0; c < 3; ++c) CHECK(std::abs(baked[c] - cpu[c]) <= span[c]);
    }
}

TEST("the sky's convolutions are the integrals they stand for, under skies with an answer in closed form") {
    const Probes probes;
    Vkm::OpenGL::setSeamlessCubes(true);  // As the backend samples them.
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);

    // A uniform sky convolves to itself, diffuse and roughest.
    const ConvolvedSky uniform(convolver, false);
    for (int face = 0; face < 6; ++face) {
        CHECK_NEAR(uniform.irradiance(face), 1.0f, 0.005f);
        CHECK_NEAR(uniform.roughest(face), 1.0f, 0.005f);
    }

    // Half a sky lights a face up whole, a level one by half and a face down not at all: the cosine's integral.
    const ConvolvedSky half(convolver, true);
    std::printf(
        "  under half a sky: up %.4f, level %.4f, down %.4f\n",
        half.irradiance(2),
        half.irradiance(4),
        half.irradiance(3)
    );
    CHECK_NEAR(half.irradiance(2), 1.0f, 0.01f);
    CHECK_NEAR(half.irradiance(4), 0.5f, 0.01f);
    CHECK(half.irradiance(3) < 0.01f);
}

TEST("a procedural sky's light is baked from its own air, though what drew since the bake began drew under another") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    const Environment clear;
    Environment hazy;
    hazy.sky.mie = 10.0f;
    // The irradiance of every face that a bake of @p env ends with, the air's tables drawn for @p drawn as it began.
    const auto lightOf = [&](const Environment& env, const Environment& drawn) {
        GLIBL ibl;
        GLSpentTextures spent;
        GLSky sky(convolver, ibl, spent);
        sky.follow(env, {});
        REQUIRE(sky.procedural(drawn).has_value());
        while (const std::optional<FrameJob::Piece> piece = sky.next()) sky.run(piece->least);
        REQUIRE(ibl.isReady());
        ibl.bindIrradiance(0);
        return boundCube(GLIBL::IRRADIANCE_SIZE);
    };
    const std::vector<float> own = lightOf(clear, clear);
    REQUIRE(lightOf(hazy, hazy) != own);
    CHECK(lightOf(clear, hazy) == own);
}

TEST("the light of the sky fades to that of changed clouds as the clouds do, also what things mirror of it, a world that arrives finds no light left between two, and no puddle shines with the glare of a low sun that the rain hides") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    Environment env;
    Clouds clouds;
    // A frame @p seconds after the last, with all the work it finds.
    const auto frame = [&](float seconds) {
        sky.followClouds(env, clouds, glm::vec3(0.0f), HEIGHT, seconds);
        sky.follow(env, {});
        while (const std::optional<FrameJob::Piece> piece = sky.clouds().next()) sky.clouds().run(piece->least);
        while (const std::optional<FrameJob::Piece> piece = sky.next()) sky.run(piece->least);
    };
    // What the ground takes of the light, and what the roughest things mirror.
    const auto shown = [&] {
        constexpr int ROUGHEST = GLIBL::PREFILTER_MIPS - 1;
        ibl.bindIrradiance(0);
        std::vector<float> ground = boundCube(GLIBL::IRRADIANCE_SIZE);
        ibl.bindPrefilter(0);
        return std::array{std::move(ground), boundCube(GLIBL::PREFILTER_SIZE >> ROUGHEST, ROUGHEST)};
    };

    frame(0.0f);
    const auto clear = shown();
    // The clouds are drawn first, and then the light is baked with them in the sky.
    clouds.cover = 1.0f;
    frame(0.0f);
    frame(0.0f);
    CHECK(shown() == clear);
    frame(0.5f * GLClouds::FADE_SECONDS);
    const auto halfway = shown();
    frame(GLClouds::FADE_SECONDS);
    const auto closed = shown();
    for (size_t light = 0; light < clear.size(); ++light) {
        float way = 0.0f, off = 0.0f;
        for (size_t i = 0; i < clear[light].size(); ++i) {
            way += std::abs(closed[light][i] - clear[light][i]);
            off += std::abs(halfway[light][i] - 0.5f * (clear[light][i] + closed[light][i]));
        }
        std::printf("  halfway it is off the middle by %.4f of the way\n", off / way);
        CHECK(off < 0.01f * way);
    }

    clouds.cover = 0.0f;
    frame(0.0f);
    frame(0.5f * GLClouds::FADE_SECONDS);
    CHECK(shown() != clear);
    sky.arrive();
    CHECK(shown() == clear);

    // How many times as bright as all of it is on average, what a puddle mirrors is at its brightest, under clouds that hold much rain or none.
    env.sky.sunElevation = 9.0f;
    clouds.cover = 1.0f;
    const auto brightest = [&](float dark) {
        constexpr int SHARP = 1;
        clouds.dark = dark;
        frame(0.0f);
        frame(0.0f);
        frame(GLClouds::FADE_SECONDS);
        ibl.bindPrefilter(0);
        const std::vector<float> mirrored = boundCube(GLIBL::PREFILTER_SIZE >> SHARP, SHARP);
        float most = 0.0f, sum = 0.0f;
        for (size_t green = 1; green < mirrored.size(); green += 4) {
            most = std::max(most, mirrored[green]);
            sum += mirrored[green];
        }
        return most * static_cast<float>(mirrored.size() / 4) / sum;
    };
    const float dry   = brightest(0.0f);
    const float rainy = brightest(0.5f);
    std::printf("  its brightest spot is %.1f times as bright as the mean where it is dry, and %.1f times in the rain\n", dry, rainy);
    CHECK(rainy < 4.0f);
    CHECK(dry > 2.0f * rainy);
}

TEST("the clouds still take the light of a sun that has all but set on the ground") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    // How many times as much of it as the ground.
    const auto more = [&](float elevation) {
        Environment env;
        env.sky.sunElevation = elevation;
        return luminance(sky.procedural(env)->cloudLight) / luminance(env.sky.lightIntensity * Atmosphere::sunlight(env.sky));
    };
    CHECK(more(1.0f) > 5.0f);
    CHECK(more(60.0f) < 1.2f);
}

TEST("a low sun draws a rainbow round the point opposite it, red outside, while the ground is still wet after a rain, and none on a dry day") {
    Screen screen;
    Scene& scene     = screen.scene();
    Environment& env = scene.environment();
    env.sky.sunElevation      = 15.0f;
    env.weather.changeSeconds = 0.0f;

    const glm::vec3 from(0.0f, 2.0f, 0.0f);
    const glm::vec3 opposite = -env.sunDirection();
    const glm::vec3 aside    = glm::normalize(glm::cross(opposite, glm::vec3(0.0f, 1.0f, 0.0f)));
    // The direction @p away degrees from that point, @p turned round it by so many from straight up.
    const auto along = [&](float away, float turned) {
        return glm::angleAxis(glm::radians(turned), opposite) * glm::angleAxis(glm::radians(away), aside) * opposite;
    };
    const EntityId eye = addEye(scene, from, from + along(41.0f, 0.0f));

    Picture dry, after;
    screen.play(16, [&](int frame) {
        if (frame == 1) {
            dry              = screen.picture();
            env.weather.rain = 1.0f;
        }
        if (frame == 14) env.weather.rain = 0.0f;
        if (frame == 16) after = screen.picture();
    }, 16);

    // How much more red than blue the sky holds so far from the point, in steps of 255.
    const auto redness = [&](const Picture& frame, float away) {
        float sum = 0.0f;
        for (int turned = -20; turned < 20; ++turned) {
            const glm::uvec2 at   = pixelOf(scene, eye, from + 100.0f * along(away, static_cast<float>(turned)));
            const glm::vec3 color = frame.at(at.x, at.y);
            sum += (color.x - color.z) / 40.0f;
        }
        return sum;
    };
    const auto bow = [&](const Picture& frame) { return redness(frame, 42.1f) - redness(frame, 40.5f); };
    std::printf("  its outside is redder than its inside by %.1f after the rain, and by %.1f on the dry day\n", bow(after), bow(dry));
    CHECK(bow(after) > 8.0f);
    CHECK(std::abs(bow(dry)) < 3.0f);
}

TEST("what reads the sky's air reads its own: the tables are drawn again for each of two airs asked for in turn, the light baked from one of them") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    const Environment clear;
    Environment hazy;
    hazy.sky.mie = 10.0f;
    sky.follow(clear, {});
    while (const std::optional<FrameJob::Piece> piece = sky.next()) sky.run(piece->least);
    REQUIRE(ibl.isReady());

    // The sunlight's transmittance 10 degrees up, from the tables drawn for @p env's sky.
    const auto transmittance = [&](const Environment& env) {
        REQUIRE(sky.procedural(env).has_value());
        sky.atmosphere().bindTransmittance(GLBindings::BakeTextureSlots::TRANSMITTANCE);
        // A dispatch's rows, all alike.
        const std::vector<glm::vec4> rows(64, glm::vec4(std::sin(glm::radians(10.0f)), 0.0f, 0.0f, 0.0f));
        return probes.run("sky_transmittance", rows).front();
    };
    const glm::vec4 own = transmittance(clear);
    CHECK(transmittance(hazy) != own);
    CHECK(transmittance(clear) == own);
}

TEST("a sun that never stops owes two bakes at the most for what was asked by one moment, and each bake under way ends") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    Environment env;
    env.sky.sunElevation = 20.0f;
    sky.follow(env, {});
    uint32_t steps = 0;  // in one bake
    while (const std::optional<FrameJob::Piece> piece = sky.next()) {
        sky.run(piece->least);
        ++steps;
    }
    REQUIRE(ibl.isReady());
    sky.follow(env, {});
    CHECK(sky.left(sky.due()) == 0u);

    // A degree a frame, more than a step of the sun's (sunStep), and a piece a frame. The mark is taken a piece into a bake, so it waits for the rest of that bake and the whole next one.
    uint32_t frames = 0;
    const auto frame = [&] {
        env.sky.sunElevation = 21.0f + static_cast<float>(frames++ % 60);
        sky.follow(env, {});
    };
    const auto step = [&] {
        if (const std::optional<FrameJob::Piece> piece = sky.next()) sky.run(piece->least);
    };
    frame();
    step();
    frame();
    const uint64_t mark = sky.due();
    uint32_t left = sky.left(mark);
    CHECK(left == 2 * steps - 1);
    bool counted = false;
    while (left > 0) {
        step();
        frame();
        counted = counted || sky.progress().total > 0;
        const uint32_t now = sky.left(mark);
        REQUIRE(now < left);
        left = now;
    }
    CHECK(!counted);
}
