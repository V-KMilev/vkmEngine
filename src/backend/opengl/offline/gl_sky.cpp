#include "offline/gl_sky.h"

#include <algorithm>
#include <cmath>

#include "gl_profiler.h"
#include "core/frame/weather/clouds.h"
#include "ecs/settings/environment.h"
#include "storage/light/gl_ibl.h"
#include "system/sky/atmosphere.h"

namespace Vkm::Engine {

namespace {

constexpr float MOON_HALO_SHARE = 0.15f;  ///< The glow around the moon, as a share of its disc's brightness, so the moon's intensity drives both.

// The clouds see the sun rise earlier and set later than the ground does.
constexpr float SUN_LEAVES  = -2.0f;  // The sun's elevation in degrees, where the moon takes over from it.
constexpr float LIGHT_FADES = 4.0f;   // Over how many degrees each fades in.

constexpr float RAIN_HIDES = 10.0f;  // How fast the light low in the sky goes out in more rain, by Clouds::dark.

constexpr glm::vec3 COVER_TINT(0.94f, 1.0f, 1.09f);  // A closed cover's gray, a little bluer than the noon sun.

bool sunLightsClouds(const Environment& env) {
    return env.sky.sunElevation > SUN_LEAVES;
}

glm::vec3 towardCloudLight(const Environment& env) {
    return sunLightsClouds(env) ? env.sunDirection() : env.moonDirection();
}

glm::vec3 lightOnClouds(const Environment& env) {
    const float over = std::min(std::abs(env.sky.sunElevation - SUN_LEAVES) / LIGHT_FADES, 1.0f);
    if (sunLightsClouds(env)) return over * env.sky.lightIntensity * Atmosphere::sunlight(env.sky, Atmosphere::EYE_ALTITUDE + Clouds::MIDDLE);
    return over * env.night.moonlightIntensity * env.night.moonlightColor;
}

// A closed cover is lit by the whole sky at once, the warm sun and the blue air, so what comes through it is gray.
glm::vec3 lightThrough(const glm::vec3& light, float closed) {
    const float gray = glm::dot(light, glm::vec3(0.2126f, 0.7152f, 0.0722f));
    return glm::mix(light, gray * COVER_TINT, closed);
}

SkyParams paramsOf(const Environment& env, const Clouds& clouds) {
    SkyParams sky;
    // From the Environment's authored angles, which the key light is aimed from too (see SkySystem), so sky and shadows agree.
    sky.sunDir         = env.sunDirection();
    sky.sunIlluminance = Atmosphere::solarIlluminance(env.sky);
    sky.air            = Atmosphere::coefficients(env.sky);
    sky.nightRadiance  = env.night.radiance;
    sky.moonDir        = env.moonDirection();
    sky.moonHalo       = env.night.moonIntensity * MOON_HALO_SHARE;
    sky.cloudLight     = (1.0f - clouds.dark) * lightThrough(lightOnClouds(env), clouds.closed());
    sky.closed         = glm::vec4(Clouds::GLOW * std::max(towardCloudLight(env).y, 0.0f) * sky.cloudLight, clouds.closed());
    sky.throughRain    = std::exp(-RAIN_HIDES * clouds.dark);
    return sky;
}

} // namespace

GLSky::GLSky(GLCubeConvolver& convolver, GLIBL& ibl, GLSpentTextures& spent)
    : m_baker(convolver), m_ibl(ibl), m_spent(spent) {}

GLSky::~GLSky() = default;

void GLSky::follow(const Environment& env, const SkyImage& image) {
    const SkySettings& settings = env.sky;
    // An image the sky no longer names is not baked, and is baked again if it is named again.
    if (settings.procedural || settings.hdrPath.empty()) forgetImage();
    m_coming = !settings.procedural && image.coming;
    if (settings.procedural) {
        SkyParams sky = paramsOf(env, m_clouds.sky().clouds);
        sky.clouds = m_clouds.lights();
        // Its first light is painted with its clouds in it.
        if (m_clouds.awaited()) m_due = m_begun + 1;
        else followProcedural(sky);
    } else if (settings.hdrPath.empty()) {
        // No image-based lighting wanted, not a failed load: the last sky goes, and a bake runs again once a scene asks for one.
        if (m_ibl.isReady() || m_baker.baking()) {
            m_ibl.release(m_spent);
            m_shown.reset();
            m_lit      = false;
            m_fadeLeft = 0.0f;
            m_baker.end();
        }
        m_due = 0;
    } else {
        followImage(image, settings.hdrPath);
    }
}

void GLSky::followClouds(const Environment& env, const Clouds& clouds, const glm::vec3& eye, uint32_t height, float seconds) {
    m_clouds.follow({clouds, {eye.x, eye.z}, towardCloudLight(env)}, height, seconds, m_spent);
    if (m_fadeLeft <= 0.0f) return;
    if (seconds >= m_fadeLeft) return show();
    PROFILE_GPU_SCOPE("Render/IBLFade");
    m_ibl.fade(seconds / m_fadeLeft);
    m_fadeLeft -= seconds;
}

std::optional<SkyParams> GLSky::procedural(const Environment& env) {
    if (!env.sky.procedural) return std::nullopt;
    const SkyParams sky = paramsOf(env, m_clouds.sky().clouds);
    drawAir(sky.air);
    return sky;
}

void GLSky::warm() {
    const SkyParams sky = paramsOf(Environment{}, Clouds{});
    drawAir(sky.air);
    m_baker.warm(sky, m_atmosphere, m_clouds);
    m_ibl.warm();
    m_clouds.warm();
}

std::optional<FrameJob::Piece> GLSky::next() {
    if (!m_baker.baking()) return std::nullopt;
    return m_baker.nextPiece();
}

uint64_t GLSky::run(uint64_t) {
    PROFILE_SCOPE("Render/IBLStep");
    PROFILE_GPU_SCOPE("Render/IBLStep");
    const uint64_t units = m_baker.nextPiece().least;
    // A sky is painted from the air's tables. Another draw may have filled the tables for another air since the bake began.
    if (m_baker.painting() && !m_baker.fromImage()) drawAir(m_baker.target().air);
    if (m_baker.advance(m_ibl, m_atmosphere, m_clouds)) {
        const bool fades = m_lit && m_shown && !m_baker.fromImage() && m_baker.target().clouds != m_shown->clouds;
        if (fades) m_fadeLeft = GLClouds::FADE_SECONDS;
        else show();
    }
    return units;
}

void GLSky::arrive() {
    // Left between two skies, the light would pass for that of the older.
    if (m_fadeLeft > 0.0f) show();
    m_lit = false;
    m_clouds.arrive();
    if (!m_baker.baking()) return;
    m_imageUpload = 0;
    m_baker.end();
}

uint32_t GLSky::left(uint64_t bake) const {
    const uint64_t ended = m_begun - (m_baker.baking() ? 1 : 0);
    if (m_due == 0 || ended >= bake) return 0;
    const uint32_t underWay = m_baker.baking() ? m_baker.steps() - m_baker.stepsDone() : 0;
    return underWay + (bake > m_begun ? m_baker.steps() : 0);
}

RenderReadiness GLSky::progress() const {
    RenderReadiness progress;
    const bool followed = m_lit && !m_baker.fromImage();
    // Owed from the start, though the bake begins once the world's first clouds are whole.
    const bool owed = m_clouds.awaited();
    if (owed || (m_baker.baking() && !followed)) {
        progress.done  = owed ? 0 : m_baker.stepsDone();
        progress.total = m_baker.steps();
    }
    return progress;
}

void GLSky::drawAir(const Atmosphere::Coefficients& air) {
    if (m_bakedAir == air) return;
    m_bakedAir = air;
    m_airBaker.bake(m_atmosphere, air);
}

void GLSky::followImage(const SkyImage& image, const std::string& name) {
    // A copy gone before the bake painted from it is never read: its page may hold another texture by the lane's run.
    if (!image.place.page) {
        if (m_baker.baking() && m_baker.fromImage() && m_baker.painting()) forgetImage();
        m_due = m_baker.baking() ? m_begun : 0;
        return;
    }
    if (image.upload == m_imageUpload) {
        m_lit = m_lit || !m_baker.baking();
        m_due = m_baker.baking() ? m_begun : 0;
        return;
    }
    // A bake that has painted its sky runs to its end: an image that changes every frame would otherwise let none end.
    if (baking() && !m_baker.painting()) {
        m_due = m_begun + 1;
        return;
    }
    m_imageUpload = image.upload;
    m_baker.begin(image.place, name);
    m_due = ++m_begun;
}

void GLSky::forgetImage() {
    m_imageUpload = 0;
    if (m_baker.baking() && m_baker.fromImage()) m_baker.end();
}

void GLSky::followProcedural(const SkyParams& sky) {
    if (baking()) {
        const bool asked = !m_baker.fromImage() && m_baker.target() == sky;
        m_due = asked ? m_begun : m_begun + 1;
        return;
    }
    if (m_ibl.isReady() && m_shown && sky == *m_shown) {
        m_lit = true;
        m_due = 0;
        return;
    }
    m_baker.begin(sky);
    m_due = ++m_begun;
}

void GLSky::show() {
    m_ibl.swap();
    m_fadeLeft = 0.0f;
    m_lit      = true;
    m_shown.reset();
    if (!m_baker.fromImage()) m_shown = m_baker.target();
    if (m_due <= m_begun) m_ibl.releaseBack(m_spent);
}

} // namespace Vkm::Engine
