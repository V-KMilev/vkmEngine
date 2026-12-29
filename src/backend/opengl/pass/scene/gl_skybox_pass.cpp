#include "pass/scene/gl_skybox_pass.h"

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_ibl.h"
#include "gl_screen_triangle.h"
#include "convention/gl_bindings.h"
#include "offline/gl_clouds.h"
#include "ecs/component/render/camera.h"
#include "core/frame/camera_data.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"
#include "system/render/data/light_data.h"
#include "ecs/component/light/light.h"
#include "system/sky/atmosphere.h"

namespace Vkm::Engine {

namespace {

// An orthographic camera would see one direction of sky across the view, so it takes a default camera's field of view at its own aspect.
glm::mat4 skyProjection(const CameraData& camera) {
    const glm::mat4& projection = camera.projection;
    if (projection[3][3] == 0.0f) return projection;
    const float aspect = projection[1][1] / projection[0][0];
    return glm::perspective(Camera{}.fovY, aspect, camera.zNear, camera.zFar);
}

// The sunlight on the drops in the air. Some hang there as long as the ground is wet after a rain.
glm::vec3 lightOnDrops(const WeatherData& weather, const glm::vec3& sunlight) {
    return glm::smoothstep(0.0f, 0.25f, weather.ground.wet) * weather.clouds.sunlight() * sunlight;
}

} // namespace

GLSkyboxPass::GLSkyboxPass(Vkm::OpenGL::Shader& program) : m_shader(program) {}

GLSkyboxPass::~GLSkyboxPass() = default;

void GLSkyboxPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;

    // With no sky to show the background stays the prepass's black - unless there is fog, which lies in front of it all the same.
    const bool sky = (ctx.skyView || ctx.ibl.isReady()) && view.environment->sky.showSkybox;
    if (!sky && !ctx.fog) return;

    // The vertex shader puts the cube at the far plane, depth 0, where the GLDepth::EYE_TEST_EQUAL GLBackend::render sets passes it. Culling stays off: the cube is seen from inside.
    ctx.sceneRender.bind();
    Vkm::OpenGL::setDepthWrite(false);

    m_shader.bind();
    bindFog(ctx).set(m_shader);
    m_shader.setUniformMatrix4fv("u_skyProjection", skyProjection(view.camera));
    m_shader.setUniform1i("u_hasSky", sky ? 1 : 0);
    m_shader.setUniform1i("u_skyView", ctx.skyView ? 1 : 0);
    m_shader.setUniform1f("u_iblIntensity", view.environment->sky.intensity);

    // Sun and moon discs and stars, for the procedural sky only. The sun's elevation sets how much night applies.
    const Environment& env = *view.environment;
    m_shader.setUniform1i("u_hasSun", ctx.sky ? 1 : 0);
    if (ctx.sky) {
        // The disc is the key light's source, as large and as bright as the sun it stands for.
        const LightData* key = view.lists.keyLight();
        const float r = key ? key->sourceRadius : Light{}.sourceRadius;
        const glm::vec3 sunlight = Atmosphere::sunlight(env.sky);
        m_shader.setUniform3fv("u_sunDir", ctx.sunDir);
        m_shader.setUniform1f("u_sunCosOuter", std::cos(r));
        m_shader.setUniform1f("u_sunCosInner", std::cos(r * DISC_CORE));
        m_shader.setUniform1f("u_sunDiscIntensity", env.sky.sunDiscIntensity * env.sky.lightIntensity);
        m_shader.setUniform3fv("u_sunColor", sunlight);
        m_shader.setUniform3fv("u_bowLight", lightOnDrops(view.weather, env.sky.lightIntensity * sunlight));

        m_shader.setUniform3fv("u_moonDir", ctx.sky->moonDir);
        m_shader.setUniform1f("u_moonIntensity", env.night.moonIntensity);
        m_shader.setUniform1f("u_moonHalo", ctx.sky->moonHalo);
        m_shader.setUniform3fv("u_nightRadiance", ctx.sky->nightRadiance);
        m_shader.setUniform4fv("u_closedSky", ctx.sky->closed);
    }

    if (ctx.clouds && ctx.sky) {
        const bool fades = true;
        ctx.clouds->set(m_shader, ctx.sky->cloudLight, fades);
    } else {
        GLClouds::setNone(m_shader);
    }

    if (ctx.skyView) {
        ctx.skyView->bindSkyView(GLBindings::SkyTextureSlots::VIEW);
    } else if (sky) {
        ctx.ibl.bindEnvCube(GLBindings::IBLTextureSlots::ENV_CUBE);
    }
    ctx.unitCube.draw();
}

} // namespace Vkm::Engine
