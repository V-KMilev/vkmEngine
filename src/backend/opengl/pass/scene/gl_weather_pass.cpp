#include "pass/scene/gl_weather_pass.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "pass/gl_frame_context.h"
#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "frame/snow/gl_snow.h"
#include "frame/light/gl_shadow_plan.h"
#include "gl_screen_triangle.h"
#include "storage/gl_target.h"
#include "storage/light/gl_cluster_grid.h"
#include "storage/light/gl_shadow_atlas.h"
#include "core/frame/weather/falling.h"
#include "core/frame/weather/weather_data.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

// A box round the eye with streaks of one kind in it.
struct GLWeatherPass::Box {
    float edge;           ///< In meters.
    float ahead;          ///< How far before the eye its middle is, in edges: what is behind the eye is not seen.
    float width;          ///< Of the largest drop or flake, of the crown it throws up, or of a card, in meters.
    float covers;         ///< The opacity of one.
    int   most;           ///< How many the hardest weather has.
    float length = 0.0f;  ///< Of a card, in meters; 0 for streaks each by itself.
    float thick  = 0.0f;  ///< Of the largest streak on a card, in meters.
};

namespace {

using Kind = GLWeatherPass::Kind;

constexpr double SPLASH_LIVES = 4096.0;  ///< After how many lives the splashes' clock begins anew.
constexpr double DRIP_CLOCK   = 1024.0;  ///< And the drips', in seconds.

constexpr float SHELTER_AHEAD = 21.6f;  ///< How far before the eye the middle of its map is, in meters: where the middle of the largest box is.

// How long the film is open for one picture, in seconds. A flake that sinks is sharp, or it looks like rain; one that flies is a streak.
constexpr float BLINK       = 1.0f / 60.0f;
constexpr float SHARP_BLINK = 1.0f / 250.0f;
constexpr float FLIES       = 18.0f;  ///< From this wind on, in m/s.

// What splashes and what drips fell as rain.
const Falling& fallingOf(Kind kind) {
    return kind == Kind::Flakes ? FALLING_SNOW : FALLING_RAIN;
}

} // namespace

GLWeatherPass::GLWeatherPass()
    : m_shader("scene/weather")
    , m_shelter("scene/weather/shelter") {}

GLWeatherPass::~GLWeatherPass() = default;

void GLWeatherPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    ctx.snow.follow(ctx.view, {ctx.mirror, ctx.stream, ctx.objects, ctx.skinPalette, ctx.spent}, !ctx.continues);
    if (!view.weather.falls() && view.weather.ground.wet <= 0.0f) {
        ctx.spent.retire(m_shelters);
        return;
    }

    // The near ones are few and quick on the screen, the far ones a fine veil.
    static constexpr Box DROPS[] = {
        {9.0f, 0.4f, 0.0040f, 0.55f, 20000},
        {22.0f, 0.4f, 0.0045f, 0.65f, 50000},
        {54.0f, 0.4f, 1.6f, 0.80f, 6000, 2.6f, 0.0120f},
    };
    static constexpr Box FLAKES[] = {
        {9.0f, 0.4f, 0.0110f, 0.90f, 31000},
        {22.0f, 0.4f, 0.0170f, 0.90f, 90000},
        {54.0f, 0.4f, 2.0f, 0.90f, 7000, 2.0f, 0.0290f},
    };
    static constexpr Box SPLASHES = {SPLASH_BOX, 0.35f, 0.075f, 0.60f, 30000};
    static constexpr Box DRIPS    = {24.0f, 0.35f, 0.0045f, 0.70f, 16000};

    const float rain = view.weather.now.rain;
    const float snow = view.weather.now.snow;
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    const Shelter shelter = findShelters(ctx);

    Vkm::OpenGL::setDepthWrite(false);
    protectReflectRoughness();
    ctx.sceneHDR.bindForwardPass();
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    m_shader.bind();
    bindFog(ctx).set(m_shader);
    bindAmbient(ctx).set(m_shader);
    ctx.clusters.bind();
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);
    if (m_shelters) m_shelters->bindSlot(GLBindings::WeatherTextureSlots::SHELTER);
    m_shader.setUniform2fv("u_shelterMiddle", shelter.middle);
    m_shader.setUniform2fv("u_shelterToward", shelter.toward);

    if (snow > 0.0f) {
        m_shader.setUniform1f("u_clock", static_cast<float>(glm::fract(view.weather.seconds / static_cast<double>(SWAY_SECONDS))));
        for (const Box& box : FLAKES) draw(ctx, Kind::Flakes, box, snow);
    }
    if (rain > 0.0f) {
        for (const Box& box : DROPS) draw(ctx, Kind::Drops, box, rain);
    }
    if (!ctx.shadowPlan.seesOpenSky()) return;
    m_waters.follow(view, (DRIPS.ahead + 0.5f) * DRIPS.edge);
    m_waters.tell(m_shader, ctx.stream);
    if (rain > 0.0f) {
        m_shader.setUniform1f("u_clock", static_cast<float>(std::fmod(view.weather.seconds / static_cast<double>(SPLASH_LIFE), SPLASH_LIVES)));
        draw(ctx, Kind::Splashes, SPLASHES, rain);
    }
    m_shader.setUniform1f("u_clock", static_cast<float>(std::fmod(view.weather.seconds, DRIP_CLOCK)));
    // A gale tears the water off an edge before it drips.
    draw(ctx, Kind::Drips, DRIPS, view.weather.ground.wet * (1.0f - view.weather.wind.strength()));
}

GLWeatherPass::Shelter GLWeatherPass::findShelters(GLFrameContext& ctx) {
    const RenderView& view  = ctx.view;
    const glm::vec2 wind    = view.weather.wind.velocity;
    const glm::vec3 forward = -glm::vec3(view.camera.invView[2]);
    const glm::vec3 middle  = view.camera.position + SHELTER_AHEAD * forward;
    const Shelter shelter = {
        glm::vec2(middle.x, middle.z),
        wind == glm::vec2(0.0f) ? glm::vec2(1.0f, 0.0f) : glm::normalize(wind)
    };
    if (!ctx.shadowPlan.seesOpenSky()) return shelter;
    if (view.weather.now.rain > 0.0f) findShelter(ctx, Kind::Drops, shelter);
    if (view.weather.now.snow > 0.0f) findShelter(ctx, Kind::Flakes, shelter);
    return shelter;
}

void GLWeatherPass::findShelter(GLFrameContext& ctx, Kind kind, const Shelter& shelter) {
    if (!m_shelters) {
        m_shelters = std::make_unique<Vkm::OpenGL::Texture>(
            "weather_shelters",
            Vkm::OpenGL::TextureShape{GL_TEXTURE_2D_ARRAY, GL_RG16F, SHELTER_RES, SHELTER_RES, 2}
        );
    }
    const Falling& falling = fallingOf(kind);
    const glm::vec4 slants = falling.slants(ctx.view.weather.wind.velocity);
    const float driven     = Falling::sinks({slants.x, slants.y}, falling.lee);
    const float eddying    = Falling::sinks({slants.z, slants.w}, falling.eddyingLee);
    m_shelters->bindImage(0, GL_WRITE_ONLY);
    m_shelter.setUniform2fv("u_middle", shelter.middle);
    m_shelter.setUniform2fv("u_toward", shelter.toward);
    m_shelter.setUniform2fv("u_sinks", {driven, eddying});
    m_shelter.setUniform1i("u_layer", kind == Kind::Flakes ? 1 : 0);
    m_shelter.dispatch(1, SHELTER_RES);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void GLWeatherPass::draw(GLFrameContext& ctx, Kind kind, const Box& box, float hard) {
    const RenderView& view = ctx.view;
    const Falling& falling = fallingOf(kind);
    // Splashes and drips stand at places of the ground, and no wind carries them on.
    const bool stands = kind == Kind::Splashes || kind == Kind::Drips;
    const glm::vec3 forward = -glm::vec3(view.camera.invView[2]);
    const glm::vec3 toward  = stands ? glm::vec3(forward.x, 0.0f, forward.z) : forward;
    const glm::vec3 center  = view.camera.position + box.ahead * box.edge * toward;
    const auto inBox = [&](const glm::dvec4& meters) { return glm::vec4(glm::fract(meters / static_cast<double>(box.edge) + 0.5)); };
    // All sizes of a stream fall the same way, so that one map says what keeps them off.
    const auto carried = [&](float share, double travel, float middle) {
        const double way = stands ? 0.0 : static_cast<double>(share / falling.speeds.z) * travel;
        return inBox(way * glm::dvec4(falling.speeds) - static_cast<double>(middle));
    };
    const glm::dvec2& travel = view.weather.wind.travel;
    const float speed = glm::length(view.weather.wind.velocity);
    const float blink = kind == Kind::Flakes ? glm::mix(SHARP_BLINK, BLINK, std::min(speed / FLIES, 1.0f)) : BLINK;
    m_shader.setUniformMatrix4fv("u_blown", glm::mat4(
        carried(falling.driven, travel.x, center.x),
        carried(falling.driven, travel.y, center.z),
        carried(falling.eddying, travel.x, center.x),
        carried(falling.eddying, travel.y, center.z)
    ));
    m_shader.setUniform4fv("u_fallen", inBox(-view.weather.seconds * glm::dvec4(falling.speeds) - static_cast<double>(center.y)));
    m_shader.setUniform4fv("u_falls", falling.speeds);
    m_shader.setUniform4fv("u_winds", falling.slants(view.weather.wind.velocity));
    m_shader.setUniform1i("u_kind", static_cast<int>(kind));
    m_shader.setUniform1f("u_box", box.edge);
    m_shader.setUniform3fv("u_center", center);
    m_shader.setUniform1f("u_blink", blink);
    m_shader.setUniform1f("u_width", box.width);
    m_shader.setUniform1f("u_long", box.length);
    m_shader.setUniform1f("u_thick", box.thick);
    m_shader.setUniform1f("u_strength", box.covers);
    // On a card as much is left out as of the cards, or light weather would come in swarms of a card each.
    const float share = box.length > 0.0f ? std::sqrt(hard) : hard;
    const float count = static_cast<float>(box.most) * share;
    m_shader.setUniform1f("u_filled", share);
    ctx.screenTri.array().drawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<int32_t>(count));
}

} // namespace Vkm::Engine
