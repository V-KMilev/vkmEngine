// The sky: an image sky's light and backdrop, the procedural sky's air, and the bakes of both.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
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
#include "ecs/settings/environment.h"
#include "gl_screen_triangle.h"
#include "offline/capture/gl_cube_convolver.h"
#include "offline/gl_air_baker.h"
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

} // namespace

TEST("a sky image newly named is read off the frame: the sky keeps its light until the image lands and is baked, then takes it") {
    const std::filesystem::path root = openCookingProject();
    writeSky(root / "warm.hdr", {0.5f, 0.2f, 0.05f});
    writeSky(root / "cool.hdr", {0.05f, 0.2f, 0.5f});

    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    scene.environment().sky.procedural = false;
    scene.environment().sky.hdrPath    = "warm.hdr";
    place(
        scene,
        shapes.sphere,
        material(screen.resources(), "test:white", glm::vec3(0.9f), 0.5f),
        glm::vec3(0.0f),
        glm::vec3(2.0f)
    );
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 4.0f}, {0.0f, 0.0f, 0.0f});

    // The cool image is named with every worker held, so its frame draws the warm light; once they are let go, the world waits for the image and its bake, and the next frame draws the cool.
    std::optional<HeldWorkers> held;
    Picture named, landed;
    bool pending = false;
    screen.play(UNDER_WAY + 2, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            held.emplace();
            scene.environment().sky.hdrPath = "cool.hdr";
        }
        if (after == 1) {
            named   = screen.picture();
            pending = assetsLoading(screen.resources()) > 0;
            held->release();
            screen.freezeUntilReady();
        }
        if (after == 2) landed = screen.picture();
    }, 16);

    const Rect ball = Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10);
    const Rect sky{0, 0, 40, 40};
    CHECK(pending);
    for (const Rect& where : {ball, sky}) {
        CHECK(named.mean(where).x > 1.5f * named.mean(where).z + 10.0f);
        CHECK(landed.mean(where).z > 1.5f * landed.mean(where).x + 10.0f);
    }
}

TEST("a world that arrives naming a sky image is covered until its image is in, and shows under that sky") {
    const std::filesystem::path root = openCookingProject();
    writeSky(root / "warm.hdr", {0.5f, 0.2f, 0.05f});
    writeSky(root / "cool.hdr", {0.05f, 0.2f, 0.5f});

    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    const Shapes shapes(screen.resources());
    EntityId eye;
    const auto build = [&](const char* sky) {
        scene.environment().sky.procedural = false;
        scene.environment().sky.hdrPath    = sky;
        place(
            scene,
            shapes.sphere,
            material(screen.resources(), "test:white", glm::vec3(0.9f), 0.5f),
            glm::vec3(0.0f),
            glm::vec3(2.0f)
        );
        eye = addEye(scene, {0.0f, 0.0f, 4.0f}, {0.0f, 0.0f, 0.0f});
    };
    build("warm.hdr");

    // Another world arrives under the cool sky with the workers held for HELD frames: it stays covered while its sky's image cannot be read, then shows lit by it.
    constexpr int HELD = 32;
    constexpr int MOST = 3000;  // The most frames it is given to show once its image can be read; it only stops a hang.
    std::optional<HeldWorkers> held;
    int coveredHeld = 0;
    int shownAt     = 0;
    double faded    = 0.0;  // Seconds played since it showed.
    Picture shown;
    SceneChange& change = screen.game().engine().sceneChange();
    screen.play(UNDER_WAY + HELD + MOST, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            held.emplace();
            scene.clear();
            change.coverUntilReady();
            build("cool.hdr");
        }
        if (after >= 1 && after <= HELD) coveredHeld += change.arrival().waiting() ? 1 : 0;
        if (after == HELD) held->release();
        if (after > HELD && shownAt == 0 && !change.arrival().waiting()) shownAt = after;
        // Taken once the screen has faded from it.
        if (shownAt == 0 || after == shownAt) return;
        faded += screen.game().clock().deltaTime();
        if (faded < LoadingSystem::FADE_SECONDS) return;
        shown = screen.picture();
        screen.finish();
    }, 16);
    std::printf("  shown %d frames on\n", shownAt);

    const Rect ball = Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10);
    const Rect sky{0, 0, 40, 40};
    CHECK(coveredHeld == HELD);
    CHECK(shownAt > 0);
    for (const Rect& where : {ball, sky}) {
        CHECK(shown.mean(where).z > 1.5f * shown.mean(where).x + 10.0f);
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

TEST("a sky's bake is its job's pieces, a step each, and one of an image whose copy goes before its first step painted from it ends") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);

    // Asking for the procedural sky begins a bake of one counted step a piece; after the last the light is ready, and the same sky asked again begins none.
    Environment env;
    sky.follow(env, {});
    REQUIRE(sky.baking());
    const uint32_t steps = sky.progress().total;
    uint32_t pieces = 0;
    while (const std::optional<FrameJob::Piece> piece = sky.next()) {
        CHECK(sky.run(piece->least) == piece->least);
        ++pieces;
        if (sky.baking()) CHECK(sky.progress().done == pieces);
    }
    CHECK(pieces == steps);
    CHECK(ibl.isReady());
    sky.follow(env, {});
    CHECK(!sky.next());

    // An image's bake ends if its copy goes before the first step painted from it: the page may hold another texture by then.
    const Vkm::OpenGL::Texture image("sky_image", {GL_TEXTURE_2D_ARRAY, GL_RGBA16F, 8, 4, 1, 1});
    env.sky.procedural = false;
    env.sky.hdrPath    = "sky.hdr";
    sky.follow(env, {{&image, 0}, 1});
    CHECK(sky.baking());
    sky.follow(env, {{&image, 0}, 1});
    CHECK(sky.baking());
    sky.follow(env, {{}, 0});
    CHECK(!sky.baking());
}

TEST("a sky whose image goes up again in every frame is baked, two bakes later at the most") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    const Vkm::OpenGL::Texture image("sky_image", {GL_TEXTURE_2D_ARRAY, GL_RGBA16F, 8, 4, 1, 1});
    Environment env;
    env.sky.procedural = false;
    env.sky.hdrPath    = "sky.hdr";

    // Its first light is awaited from the frame that names it while the image is on its way, and not when none will come.
    sky.arrive();
    sky.follow(env, {{}, 0, true});
    CHECK(sky.awaited());
    sky.follow(env, {{}, 0});
    CHECK(!sky.awaited());

    uint64_t upload = 1;
    const auto frame = [&] {
        sky.follow(env, {{&image, 0}, upload++});
        if (const std::optional<FrameJob::Piece> piece = sky.next()) sky.run(piece->least);
    };
    frame();
    REQUIRE(sky.baking());
    frame();
    sky.follow(env, {{&image, 0}, upload++});
    const uint64_t mark = sky.due();
    const uint32_t steps = sky.progress().total;
    uint32_t left = sky.left(mark);
    CHECK(left > steps);
    CHECK(left < 2 * steps);
    while (left > 0) {
        frame();
        const uint32_t now = sky.left(mark);
        REQUIRE(now < left);
        left = now;
    }
    CHECK(ibl.isReady());
    CHECK(!sky.awaited());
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
        GLint bound = 0;
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &bound);
        std::vector<float> texels(static_cast<size_t>(6 * 4 * GLIBL::IRRADIANCE_SIZE * GLIBL::IRRADIANCE_SIZE));
        glGetTextureImage(
            static_cast<GLuint>(bound),
            0,
            GL_RGBA,
            GL_FLOAT,
            static_cast<GLsizei>(texels.size() * sizeof(float)),
            texels.data()
        );
        return texels;
    };
    const std::vector<float> own = lightOf(clear, clear);
    REQUIRE(lightOf(hazy, hazy) != own);
    CHECK(lightOf(clear, hazy) == own);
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
