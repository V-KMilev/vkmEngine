#include "pass/scene/gl_rain_pass.h"

#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "pass/gl_frame_context.h"
#include "convention/gl_bindings.h"
#include "frame/light/gl_shadow_plan.h"
#include "gl_screen_triangle.h"
#include "storage/gl_target.h"
#include "storage/light/gl_cluster_grid.h"
#include "storage/light/gl_shadow_atlas.h"
#include "core/frame/weather/weather_data.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

// A box round the eye with streaks of one kind in it.
struct Box {
    float edge;    // In meters.
    float ahead;   // How far before the eye its middle is, in edges: what is behind the eye is not seen.
    float width;   // Of a streak, in meters.
    float covers;  // The opacity of one.
    int   most;    // How many a downpour has.
};

struct Shell {
    Box   box;
    float falls;  // In m/s: larger drops fall faster.
};

// The near drops are few, long and quick on the screen, the far ones a fine veil.
constexpr Shell SHELLS[] = {
    {{9.0f, 0.4f, 0.0030f, 0.34f, 9000}, 8.5f},
    {{22.0f, 0.4f, 0.0035f, 0.42f, 22000}, 7.5f},
    {{54.0f, 0.4f, 0.0050f, 0.55f, 36000}, 7.0f},
};
constexpr Box SPLASHES = {17.0f, 0.35f, 0.0030f, 0.70f, 16000};

constexpr double SPLASH_LIVES = 4096.0;  // After how many lives the splashes' clock begins anew.

} // namespace

GLRainPass::GLRainPass() : m_shader("scene/rain") {}

GLRainPass::~GLRainPass() = default;

void GLRainPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    const Rain& rain = view.weather.rain;
    if (rain.fall <= 0.0f) return;

    Vkm::OpenGL::setDepthWrite(false);
    protectReflectRoughness();
    ctx.sceneHDR.bindForwardPass();
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    m_shader.bind();
    bindFog(ctx).set(m_shader);
    bindAmbient(ctx).set(m_shader);
    ctx.clusters.bind();
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);

    const glm::vec3 forward = -glm::vec3(view.camera.invView[2]);
    const auto draw = [&](const Box& box, const glm::vec3& toward, const glm::dvec3& travel) {
        const glm::vec3  center = view.camera.position + box.ahead * box.edge * toward;
        const glm::dvec3 shift  = glm::fract((travel - glm::dvec3(center)) / static_cast<double>(box.edge) + 0.5);
        m_shader.setUniform1f("u_box", box.edge);
        m_shader.setUniform3fv("u_center", center);
        m_shader.setUniform3fv("u_shift", glm::vec3(shift));
        m_shader.setUniform1f("u_width", box.width);
        m_shader.setUniform1f("u_strength", box.covers);
        // A harder rain has larger drops too, so its drops are not as many more.
        const float count = static_cast<float>(box.most) * std::sqrt(rain.fall);
        ctx.screenTri.array().drawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<int32_t>(count));
    };

    const Wind& wind = view.weather.wind;
    m_shader.setUniform1i("u_splashes", 0);
    for (const Shell& shell : SHELLS) {
        const double fallen = view.worldSeconds * static_cast<double>(shell.falls);
        m_shader.setUniform3fv("u_velocity", glm::vec3(wind.velocity.x, -shell.falls, wind.velocity.y));
        draw(shell.box, forward, glm::dvec3(wind.travel.x, -fallen, wind.travel.y));
    }

    if (!ctx.shadowPlan.seesOpenSky()) return;
    const double lives = view.worldSeconds / static_cast<double>(SPLASH_LIFE);
    m_shader.setUniform1i("u_splashes", 1);
    m_shader.setUniform1f("u_clock", static_cast<float>(std::fmod(lives, SPLASH_LIVES)));
    draw(SPLASHES, glm::vec3(forward.x, 0.0f, forward.z), glm::dvec3(0.0));
}

} // namespace Vkm::Engine
