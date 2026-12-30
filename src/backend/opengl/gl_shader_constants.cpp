#include "gl_shader_constants.h"

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>

#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "convention/gl_shader_path.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_material.h"
#include "frame/draw/gl_draw_list.h"
#include "frame/draw/gl_occlusion_cull.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_shape.h"
#include "frame/water/gl_water.h"
#include "frame/snow/gl_snow.h"
#include "frame/snow/gl_snow_tracks.h"
#include "frame/gl_weather.h"
#include "offline/gl_clouds.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_lightmap_baker.h"
#include "pass/light/gl_gtao_pass.h"
#include "pass/light/gl_reflection_pass.h"
#include "pass/post/gl_upscale_pass.h"
#include "pass/scene/gl_particle_pass.h"
#include "pass/scene/gl_skybox_pass.h"
#include "pass/scene/gl_weather_pass.h"
#include "storage/gl_decal_bins.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_cluster_grid.h"
#include "storage/light/gl_fog_volume.h"
#include "storage/light/gl_ibl.h"
#include "storage/light/gl_probe_array.h"
#include "storage/light/gl_shadow_atlas.h"
#include "core/render_mode.h"
#include "debug/draw/debug_line.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"
#include "ecs/settings/night_sky_settings.h"
#include "ecs/settings/wave_settings.h"
#include "core/frame/water/iced_water.h"
#include "core/frame/water/swell.h"
#include "core/frame/water/wave_spectrum.h"
#include "core/frame/water/wave_surface.h"
#include "core/frame/weather/clouds.h"
#include "core/frame/weather/weather_data.h"
#include "core/frame/weather/wind.h"
#include "io/project/render_settings.h"
#include "resource/asset/material_asset.h"
#include "system/render/data/decal_data.h"
#include "system/render/exposure.h"
#include "system/render/render_limits.h"
#include "system/sky/atmosphere.h"
#include "core/frame/splash_frame.h"
#include "core/frame/ui_draw_data.h"

namespace Vkm::Engine {

namespace {

// Scientific, so it reads as neither an int nor six digits.
std::string number(float value) {
    std::ostringstream out;
    out << std::scientific << std::setprecision(8) << value;
    return out.str();
}

void writeLimits(std::ostream& out) {
    out << "const int   MAX_LIGHTS              = " << Config::MAX_LIGHTS              << ";\n"
        << "const int   SHADOW_TILES_2D         = " << SHADOW_TILES_2D                 << ";\n"
        << "const float SHADOW_NEAR             = " << number(SHADOW_NEAR)             << ";\n"
        << "const float SHADOW_BIAS             = " << number(Light::SHADOW_BIAS)      << ";\n"
        << "const float SHADOW_NORMAL_BIAS      = " << number(Light::SHADOW_NORMAL_BIAS) << ";\n"
        << "const int   OPEN_SKY_RES            = " << GLShadowAtlas::OPEN_SKY_RES     << ";\n"
        << "const int   NUM_CASCADES            = " << NUM_CASCADES                    << ";\n"
        << "const int   CLUSTER_X               = " << GLClusterGrid::CLUSTER_X        << ";\n"
        << "const int   CLUSTER_Y               = " << GLClusterGrid::CLUSTER_Y        << ";\n"
        << "const int   CLUSTER_Z               = " << GLClusterGrid::CLUSTER_Z        << ";\n"
        << "const int   NUM_CLUSTERS            = " << GLClusterGrid::NUM_CLUSTERS     << ";\n"
        << "const int   LIGHT_WORDS             = " << GLClusterGrid::LIGHT_WORDS      << ";\n"
        << "const int   MAX_PROBES              = " << GLProbeArray::MAX_PROBES << ";\n"
        // A LOD index, so one less than the mip count each cube carries.
        << "const float MAX_REFLECTION_LOD      = " << (GLIBL::PREFILTER_MIPS - 1)   << ".0;\n"
        << "const float MAX_PROBE_LOD           = " << (GLProbeArray::PREFILTER_MIPS - 1) << ".0;\n";
}

void writeWater(std::ostream& out) {
    out << "const int   MAX_WAVE_SURGES         = " << WaveSettings::MAX_SURGES << ";\n"
        << "const int   SWELL_FIELD             = " << SWELL_FIELD << ";\n"
        << "const int   MAX_SWELL_CASCADES      = " << MAX_SWELL_CASCADES << ";\n"
        << "const int   RIPPLE_FIELDS           = " << RIPPLE_FIELDS << ";\n"
        << "const int   WAVE_INVERSE_STEPS      = " << WaveSurface::INVERSE_STEPS << ";\n"
        << "const float WAVE_INVERSE_TOLERANCE  = " << number(WaveSurface::INVERSE_TOLERANCE) << ";\n"
        << "const float GRAVITY                 = " << number(WaveSpectrum::GRAVITY) << ";\n"
        << "const float SURGE_WHOLE             = " << number(WaveSurface::SURGE_WHOLE) << ";\n"
        << "const float JONSWAP_GAMMA           = " << number(JONSWAP_GAMMA) << ";\n"
        << "const float JONSWAP_SIGMA_BELOW     = " << number(JONSWAP_SIGMA_BELOW) << ";\n"
        << "const float JONSWAP_SIGMA_ABOVE     = " << number(JONSWAP_SIGMA_ABOVE) << ";\n"
        << "const int   RIPPLE_FIELD            = " << RIPPLE_FIELD_SIZE << ";\n"
        << "const float SHORE_NOTHING           = " << number(GLWater::SHORE_NOTHING) << ";\n";
}

void writeWeather(std::ostream& out) {
    out << "const int   GUST_WAVES              = " << Wind::GUST_WAVES << ";\n"
        << "const float WIND_STRONG             = " << number(Wind::STRONG) << ";\n"
        << "const float WIND_MOST               = " << number(Wind::MOST) << ";\n"
        << "const float WIND_FLUTTER            = " << number(Wind::FLUTTER) << ";\n"
        << "const float BLOWN_HIGH              = " << number(WeatherData::BLOWN_HIGH) << ";\n"
        << "const float BLOWN_TILE              = " << number(GLWeather::BLOWN_TILE) << ";\n"
        << "const int   SNOW_RINGS              = " << GLSnow::RINGS << ";\n"
        << "const int   SNOW_CELLS              = " << GLSnow::CELLS << ";\n"
        << "const int   SNOW_MARGIN             = " << GLSnow::MARGIN << ";\n"
        << "const int   SNOW_BLOCK              = " << GLSnow::BLOCK << ";\n"
        << "const int   SNOW_FINE               = " << GLSnow::FINE << ";\n"
        << "const int   SNOW_LAYERS             = " << GLSnow::LAYERS << ";\n"
        << "const int   SNOW_SURFACES           = " << GLSnow::SURFACES << ";\n"
        << "const int   SNOW_TRACKS_RINGS       = " << GLSnow::TRACKS_RINGS << ";\n"
        << "const float SNOW_TEXEL              = " << number(GLSnow::TEXEL) << ";\n"
        << "const float SNOW_NONE               = " << number(GLSnowGround::NONE) << ";\n"
        << "const int   SNOW_GROUND_RES         = " << GLSnowGround::RES << ";\n"
        << "const float SNOW_GROUND_REACH       = " << number(GLSnowGround::REACH) << ";\n"
        << "const int   SNOW_TILE               = " << GLSnowGround::TILE << ";\n"
        << "const int   SNOW_BLOWN              = " << GLSnowGround::BLOWN << ";\n"
        << "const int   TRACKS_RES              = " << GLSnowTracks::RES << ";\n"
        << "const float TRACKS_TEXEL            = " << number(GLSnowTracks::TEXEL) << ";\n"
        << "const int   TRACKS_LASTS            = " << GLSnowTracks::LASTS << ";\n"
        << "const float ICE_CLOSED              = " << number(IcedWater::CLOSED) << ";\n"
        << "const float CLOUD_FOOT              = " << number(Clouds::FOOT) << ";\n"
        << "const float CLOUD_TOP               = " << number(Clouds::TOP) << ";\n"
        << "const float CLOUD_MIDDLE            = " << number(Clouds::MIDDLE) << ";\n"
        << "const float CLOUD_GLOW              = " << number(Clouds::GLOW) << ";\n"
        << "const float CLOUD_THROUGH           = " << number(Clouds::THROUGH) << ";\n"
        << "const float CLOUD_AIR               = " << number(Clouds::AIR) << ";\n"
        << "const float CLOUD_COVER_TILE        = " << number(GLWeather::CLOUD_TILE) << ";\n"
        << "const float CLOUD_BODY_TILE         = " << number(GLClouds::BODY_TILE) << ";\n"
        << "const float CLOUD_EDGE_TILES        = " << number(GLClouds::EDGE_TILES) << ";\n"
        << "const float CLOUD_SUN_MOST          = " << number(GLClouds::SUN_MOST) << ";\n";
}

void writePasses(std::ostream& out) {
    out << "const int   FOG_SLICES              = " << GLFogVolume::SLICES << ";\n"
        << "const float FOG_FIRST               = " << number(GLFogVolume::FIRST) << ";\n"
        << "const float FOG_REACH               = " << number(GLFogVolume::REACH) << ";\n"
        << "const int   EXPOSURE_BINS           = " << Exposure::BINS << ";\n"
        << "const int   EXPOSURE_STRIDE         = " << Exposure::STRIDE << ";\n"
        << "const float EXPOSURE_MIN_LOG        = " << number(Exposure::MIN_LOG) << ";\n"
        << "const float EXPOSURE_MAX_LOG        = " << number(Exposure::MAX_LOG) << ";\n"
        << "const float UI_TEXT_MARK            = " << number(UI_TEXT_MARK) << ";\n"
        << "const float IDENT_SECONDS           = " << number(IDENT_SECONDS) << ";\n"
        << "const float PARTICLE_BEND_REACH     = " << number(GLParticlePass::BEND_REACH) << ";\n"
        << "const float SPLASH_BOX              = " << number(GLWeatherPass::SPLASH_BOX) << ";\n"
        << "const int   WEATHER_DROPS           = " << static_cast<int>(GLWeatherPass::Kind::Drops) << ";\n"
        << "const int   WEATHER_SPLASHES        = " << static_cast<int>(GLWeatherPass::Kind::Splashes) << ";\n"
        << "const int   WEATHER_DRIPS           = " << static_cast<int>(GLWeatherPass::Kind::Drips) << ";\n"
        << "const int   WEATHER_FLAKES          = " << static_cast<int>(GLWeatherPass::Kind::Flakes) << ";\n"
        << "const float FLAKE_SWAY_SECONDS      = " << number(GLWeatherPass::SWAY_SECONDS) << ";\n"
        << "const int   SHELTER_RES             = " << GLWeatherPass::SHELTER_RES << ";\n"
        << "const float SHELTER_TEXEL           = " << number(GLWeatherPass::SHELTER_TEXEL) << ";\n"
        << "const int   FILM_NONE               = " << static_cast<int>(GLReflectionPass::Film::None) << ";\n"
        << "const int   FILM_LEFT               = " << static_cast<int>(GLReflectionPass::Film::Left) << ";\n"
        << "const int   FILM_ALONE              = " << static_cast<int>(GLReflectionPass::Film::Alone) << ";\n"
        << "const float SSR_MAX_ROUGHNESS       = " << number(GLReflectionPass::MAX_ROUGHNESS) << ";\n"
        << "const float SSR_MAX_DISTANCE        = " << number(GLReflectionPass::MAX_DISTANCE) << ";\n"
        << "const float GTAO_RADIUS             = " << number(GLGTAOPass::RADIUS) << ";\n"
        << "const float GTAO_VIEWMODEL_RADIUS   = " << number(GLGTAOPass::VIEWMODEL_RADIUS) << ";\n"
        << "const float GTAO_INTENSITY          = " << number(GLGTAOPass::INTENSITY) << ";\n"
        << "const float GTAO_POWER              = " << number(GLGTAOPass::POWER) << ";\n"
        << "const float RCAS_SHARPNESS          = " << number(std::exp2(-GLUpscalePass::RCAS_ATTENUATION)) << ";\n";
}

void writeDraws(std::ostream& out) {
    using CullSet = GLOcclusionCull::Set;
    out << "const uint  INSTANCE_FLAG_VIEWMODEL = " << INSTANCE_FLAG_VIEWMODEL << "u;\n"
        << "const uint  INSTANCE_FLAG_FIXED     = " << INSTANCE_FLAG_FIXED << "u;\n"
        << "const uint  INSTANCE_FLAG_GROUND    = " << INSTANCE_FLAG_GROUND << "u;\n"
        << "const uint  DECAL_LANDS_SCENERY     = " << surfaceBits(LandsOn::Scenery) << "u;\n"
        << "const uint  DECAL_LANDS_MOVABLE     = " << surfaceBits(LandsOn::Movable) << "u;\n"
        << "const uint  DECAL_MAP_COLOR         = " << GLDecalBins::MAP_COLOR << "u;\n"
        << "const uint  DECAL_MAP_NORMAL        = " << GLDecalBins::MAP_NORMAL << "u;\n"
        << "const uint  DECAL_MAP_SURFACE       = " << GLDecalBins::MAP_SURFACE << "u;\n"
        << "const uint  DECAL_MAP_COMING        = " << GLDecalBins::MAP_COMING << "u;\n"
        << "const uint  INSTANCE_SWAY_SHIFT     = " << INSTANCE_SWAY_SHIFT << "u;\n"
        << "const uint  INSTANCE_SWAY_MASK      = " << INSTANCE_SWAY_MASK << "u;\n"
        << "const float INSTANCE_SWAY_ONE       = " << number(INSTANCE_SWAY_ONE) << ";\n"
        << "const uint  INSTANCE_WATER_SHIFT    = " << INSTANCE_WATER_SHIFT << "u;\n"
        << "const uint  INSTANCE_OBJECT_BITS    = " << INSTANCE_OBJECT_BITS << "u;\n"
        << "const uint  INSTANCE_OBJECT_MASK    = " << INSTANCE_OBJECT_MASK << "u;\n"
        << "const uint  INSTANCE_FADE_STEPS     = " << INSTANCE_FADE_STEPS << "u;\n"
        << "const uint  INSTANCE_FADES_IN       = " << INSTANCE_FADES_IN << "u;\n"
        << "const int   CULL_SET_SEEN           = " << static_cast<int>(CullSet::Seen) << ";\n"
        << "const int   CULL_SET_REVEALED       = " << static_cast<int>(CullSet::Revealed) << ";\n"
        << "const int   CULL_SET_SHOWN          = " << static_cast<int>(CullSet::Shown) << ";\n"
        << "const float VIEWMODEL_DEPTH_SHARE   = " << number(GLDepth::VIEWMODEL_SHARE) << ";\n"
        << "const float NEAR_DEPTH              = " << number(GLDepth::EYE_NEAR) << ";\n"
        << "const float FAR_DEPTH               = " << number(GLDepth::EYE_CLEAR) << ";\n";
}

void writeSky(std::ostream& out) {
    namespace A = Atmosphere;
    const glm::vec3 ozone = A::OZONE_ABSORPTION;
    out << "const float STAR_INTENSITY          = " << number(NightSkySettings::STAR_INTENSITY) << ";\n"
        << "const float STAR_DENSITY            = " << number(NightSkySettings::STAR_DENSITY) << ";\n"
        << "const float MOON_COS_OUTER          = " << number(std::cos(NightSkySettings::MOON_ANGULAR_RADIUS)) << ";\n"
        << "const float MOON_COS_INNER          = " << number(std::cos(NightSkySettings::MOON_ANGULAR_RADIUS * GLSkyboxPass::DISC_CORE)) << ";\n"
        // The twilight band the night sky rises through, as the sine of the elevation.
        << "const float SKY_TWILIGHT = " << number(std::sin(glm::radians(NightSkySettings::TWILIGHT_DEGREES))) << ";\n"
        << "const vec2  TRANSMITTANCE_LUT_SIZE  = vec2(" << GLAtmosphere::TRANSMITTANCE_WIDTH << ".0, " << GLAtmosphere::TRANSMITTANCE_HEIGHT << ".0);\n"
        << "const vec2  MULTISCATTERING_LUT_SIZE = vec2(" << GLAtmosphere::MULTISCATTERING_SIZE << ".0, " << GLAtmosphere::MULTISCATTERING_SIZE << ".0);\n"
        << "const vec2  SKY_VIEW_LUT_SIZE       = vec2(" << GLAtmosphere::SKY_VIEW_WIDTH << ".0, " << GLAtmosphere::SKY_VIEW_HEIGHT << ".0);\n"
        << "const float ATMOSPHERE_PLANET_RADIUS     = " << number(A::PLANET_RADIUS) << ";\n"
        << "const float ATMOSPHERE_TOP_RADIUS        = " << number(A::TOP_RADIUS) << ";\n"
        << "const float ATMOSPHERE_EYE_ALTITUDE      = " << number(A::EYE_ALTITUDE) << ";\n"
        << "const float ATMOSPHERE_RAYLEIGH_HEIGHT   = " << number(A::RAYLEIGH_SCALE_HEIGHT) << ";\n"
        << "const float ATMOSPHERE_MIE_HEIGHT        = " << number(A::MIE_SCALE_HEIGHT) << ";\n"
        << "const float ATMOSPHERE_OZONE_ALTITUDE    = " << number(A::OZONE_ALTITUDE) << ";\n"
        << "const float ATMOSPHERE_OZONE_HALF_WIDTH  = " << number(A::OZONE_HALF_WIDTH) << ";\n"
        << "const vec3  ATMOSPHERE_OZONE_ABSORPTION  = vec3("
        << number(ozone.x) << ", " << number(ozone.y) << ", " << number(ozone.z) << ");\n"
        << "const float ATMOSPHERE_GROUND_ALBEDO     = " << number(A::GROUND_ALBEDO) << ";\n"
        << "const int   ATMOSPHERE_TRANSMITTANCE_STEPS = " << A::TRANSMITTANCE_STEPS << ";\n"
        << "const float ATMOSPHERE_MIE_G             = " << number(A::MIE_G) << ";\n";
}

void writeModes(std::ostream& out) {
    int mode = 0;
    uint32_t shaded = 0;
#define VKM_RENDER_MODE_GLSL(name, label, glsl, isShaded) \
    if (isShaded) shaded |= 1u << mode;                   \
    out << "const int   MODE_" #glsl " = " << mode++ << ";\n";
    VKM_RENDER_MODES(VKM_RENDER_MODE_GLSL)
#undef VKM_RENDER_MODE_GLSL
    out << "const int   MODE_SHADED_MASK = " << shaded << ";\n";

    int tonemap = 0;
#define VKM_TONEMAP_GLSL(name, label, glsl) \
    out << "const int   TONEMAP_" #glsl " = " << tonemap++ << ";\n";
    VKM_TONEMAPS(VKM_TONEMAP_GLSL)
#undef VKM_TONEMAP_GLSL
}

// Macros, not consts: before GLSL 4.40 a layout qualifier takes only an integer literal.
void writeBindings(std::ostream& out) {
#define VKM_GL_BINDING_GLSL(group, name, value, glsl, doc) \
    out << "#define " #glsl " " << GLBindings::group::name << "\n";
    VKM_GL_BINDINGS(VKM_GL_BINDING_GLSL)
#undef VKM_GL_BINDING_GLSL
}

void writeKinds(std::ostream& out) {
    using LightmapKind = GLLightmapBaker::LightKind;
    out << "const int   LIGHT_DIRECTIONAL   = " << static_cast<int>(LightType::Directional)    << ";\n"
        << "const int   LIGHT_POINT         = " << static_cast<int>(LightType::Point)          << ";\n"
        << "const int   LIGHT_SPOT          = " << static_cast<int>(LightType::Spot)           << ";\n"
        << "const int   MAT_OPAQUE          = " << static_cast<int>(MaterialType::Opaque)      << ";\n"
        << "const int   MAT_TRANSPARENT     = " << static_cast<int>(MaterialType::Transparent) << ";\n"
        << "const int   MAT_UNLIT           = " << static_cast<int>(MaterialType::Unlit)       << ";\n"
        << "const int   MAT_ALPHA_MASK      = " << static_cast<int>(MaterialType::AlphaMask)   << ";\n"
        << "const int   MATERIAL_MAX_LAYERS = " << MaterialAsset::MAX_LAYERS                  << ";\n"
        << "const int   MATERIAL_MAP_LAYER_VECS = " << MATERIAL_MAP_LAYER_VECS                << ";\n"
        << "const int   LAYER_COPY_LAYER_COLOR = " << static_cast<int>(GLLayerMaps::Copy::LayerColor) << ";\n"
        << "const int   LAYER_COPY_DECAL_COLOR = " << static_cast<int>(GLLayerMaps::Copy::DecalColor) << ";\n"
        << "const int   LAYER_COPY_SURFACE     = " << static_cast<int>(GLLayerMaps::Copy::Surface)    << ";\n"
        << "const int   PARTICLE_ADDITIVE   = " << static_cast<int>(ParticleBlend::Additive)   << ";\n"
        << "const int   PARTICLE_ALPHA      = " << static_cast<int>(ParticleBlend::Alpha)      << ";\n"
        << "const int   PARTICLE_DISTORTION = " << static_cast<int>(ParticleBlend::Distortion) << ";\n"
        << "const int   PARTICLES_ALL       = " << static_cast<int>(GLParticlePass::Shown::All)    << ";\n"
        << "const int   PARTICLES_BEHIND    = " << static_cast<int>(GLParticlePass::Shown::Behind) << ";\n"
        << "const int   PARTICLES_BEFORE    = " << static_cast<int>(GLParticlePass::Shown::Before) << ";\n"
        << "const uint  DEBUG_GHOSTED       = " << static_cast<int>(DebugDepth::Ghosted)       << "u;\n"
        << "const uint  DEBUG_HIDDEN        = " << static_cast<int>(DebugDepth::Hidden)        << "u;\n"
        << "const uint  DEBUG_ON_TOP        = " << static_cast<int>(DebugDepth::OnTop)         << "u;\n"
        << "const int   LIGHTMAP_KIND_SUN   = " << static_cast<int>(LightmapKind::Sun)   << ";\n"
        << "const int   LIGHTMAP_KIND_SPOT  = " << static_cast<int>(LightmapKind::Spot)  << ";\n"
        << "const int   LIGHTMAP_KIND_POINT = " << static_cast<int>(LightmapKind::Point) << ";\n"
        << "const int   LIGHTMAP_KIND_SKY   = " << static_cast<int>(LightmapKind::Sky)   << ";\n"
        << "const int   RELIGHT_DIRECTIONAL_HEAD = " << GLIrradianceBaker::RELIGHT_DIRECTIONAL_HEAD << ";\n"
        << "const int   RELIGHT_OUTSIDE_HEAD     = " << GLIrradianceBaker::RELIGHT_OUTSIDE_HEAD << ";\n"
        << "const int   RELIGHT_CELL_HEADS       = " << GLIrradianceBaker::RELIGHT_CELL_HEADS << ";\n";
    static_assert(static_cast<int>(LightType::Count) == 3, "A light type the shaders are not told about");
    static_assert(static_cast<int>(MaterialType::Count) == 4, "A material type the shaders are not told about");
    static_assert(static_cast<int>(ParticleBlend::Count) == 3, "A particle blend the shaders are not told about");
    static_assert(static_cast<int>(DebugDepth::Count) == 3, "A debug depth mode the shaders are not told about");
    static_assert(static_cast<int>(GLLayerMaps::Copy::Count) == 3, "A layer copy the shaders are not told about");
    static_assert(static_cast<int>(LightmapKind::Count) == 4, "A lightmap light kind the shaders are not told about");
}

} // namespace

std::string shaderConstants() {
    std::ostringstream out;
    writeLimits(out);
    writeWater(out);
    writeWeather(out);
    writePasses(out);
    writeDraws(out);
    writeSky(out);
    writeModes(out);
    writeBindings(out);
    writeKinds(out);
    return out.str();
}

Vkm::OpenGL::ShaderSources shaderSources() {
    return {shaderPath(), "include", shaderConstants()};
}

} // namespace Vkm::Engine
