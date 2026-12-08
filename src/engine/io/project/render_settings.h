#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief The tone mapping curves: the enumerator, the label, and the suffix of the shaders' constant (`TONEMAP_<suffix>`).
 *
 * project.json stores the label, so renaming one breaks saved projects.
 */
#define VKM_TONEMAPS(X)                \
    X(ACES,  "ACES (filmic)",  ACES)    \
    X(Hable, "Hable (filmic)", HABLE)

/**
 * @brief The curve that brings linear HDR light into the range of the display.
 *
 * ACES is Hill's fit of the RRT and ODT, and Hable is softer.
 */
enum class Tonemap : uint8_t {
#define VKM_TONEMAP_ENUMERATOR(name, label, glsl) name,
    VKM_TONEMAPS(VKM_TONEMAP_ENUMERATOR)
#undef VKM_TONEMAP_ENUMERATOR
    Count,  ///< For the reflection, not a curve.
};

/**
 * @brief The render settings that a game or a user can change.
 *
 * A project saves every field in the reflect block below.
 */
struct RenderSettings {
    bool gtao  = true;
    bool bloom = true;
    bool ssr   = true;

    bool ssrHalfResolution = false;

    Tonemap tonemap = Tonemap::ACES;

    float exposure = 1.0f;

    bool  autoExposure    = false;
    float exposureMinimum = -4.0f;
    float exposureMaximum = 8.0f;

    std::string gradingLut;
    float       gradingStrength = 1.0f;

    bool occlusionCulling = false;

    uint32_t msaaSamples = 4;

    uint32_t textureAnisotropy = 16;

    uint32_t shadowResolution = 4096;
    bool     softShadows      = true;

    uint32_t probeResolution = 256;

    float renderScale = 1.0f;

    static constexpr uint32_t MSAA_SAMPLE_COUNTS[] = {1, 2, 4, 8};           ///< 1 means no MSAA.
    static constexpr uint32_t SHADOW_RESOLUTIONS[] = {1024, 2048, 4096};
    static constexpr uint32_t PROBE_RESOLUTIONS[]  = {128, 256, 512, 1024};

    static constexpr float MIN_RENDER_SCALE = 0.5f;
    static constexpr float MAX_RENDER_SCALE = 1.0f;

    static constexpr float MOST_EXPOSURE_STOPS = 12.0f;  ///< The limit of exposureMinimum and exposureMaximum either way, in stops.

    /**
     * @brief The size that the scene is drawn at, by renderScale.
     *
     * @param viewportPixels The width or the height of the viewport.
     * @return In pixels. 0 only for 0.
     */
    uint32_t sceneExtent(uint32_t viewportPixels) const {
        return static_cast<uint32_t>(std::lround(static_cast<float>(viewportPixels) * renderScale));
    }

    /**
     * @brief Replace each value that the renderer does not support with the one in @p kept.
     *
     * @param settings Changed in place.
     * @param kept     Where the replacements come from.
     * @return The replaced fields, by their keys in project.json.
     */
    static std::vector<const char*> revertUnrenderable(RenderSettings& settings, const RenderSettings& kept) {
        const auto listed = [](const auto& list, uint32_t value) {
            return std::find(std::begin(list), std::end(list), value) != std::end(list);
        };
        std::vector<const char*> reverted;
        const auto revert = [&](bool takes, const char* key, auto RenderSettings::*field) {
            if (takes) return;
            settings.*field = kept.*field;
            reverted.push_back(key);
        };
        revert(listed(MSAA_SAMPLE_COUNTS, settings.msaaSamples), "msaaSamples", &RenderSettings::msaaSamples);
        revert(listed(SHADOW_RESOLUTIONS, settings.shadowResolution), "shadowResolution", &RenderSettings::shadowResolution);
        revert(listed(PROBE_RESOLUTIONS, settings.probeResolution), "probeResolution", &RenderSettings::probeResolution);
        revert(settings.renderScale >= MIN_RENDER_SCALE && settings.renderScale <= MAX_RENDER_SCALE, "renderScale", &RenderSettings::renderScale);
        revert(settings.textureAnisotropy >= 1, "textureAnisotropy", &RenderSettings::textureAnisotropy);
        revert(std::abs(settings.exposureMinimum) <= MOST_EXPOSURE_STOPS, "exposureMinimum", &RenderSettings::exposureMinimum);
        revert(std::abs(settings.exposureMaximum) <= MOST_EXPOSURE_STOPS, "exposureMaximum", &RenderSettings::exposureMaximum);
        return reverted;
    }

    /**
     * @brief The number of squares in a gradingLut strip.
     *
     * @param width  In texels.
     * @param height In texels. It is also N, the side of one square.
     * @return N when the image is N squares side by side and N is 2 or more, else 0.
     */
    static uint32_t gradingLutSize(uint32_t width, uint32_t height) {
        if (height < 2 || uint64_t{height} * height != width) return 0;
        return height;
    }

    /// Whether saving @p other would write the same render block.
    bool operator==(const RenderSettings& other) const;
    bool operator!=(const RenderSettings& other) const { return !(*this == other); }
};

} // namespace Vkm::Engine

#define VKM_TONEMAP_LABEL(name, label, glsl) label,
VKM_ENUM_NAMES(::Vkm::Engine::Tonemap, VKM_TONEMAPS(VKM_TONEMAP_LABEL))
#undef VKM_TONEMAP_LABEL

VKM_REFLECT_BEGIN(::Vkm::Engine::RenderSettings)
    VKM_F(tonemap, "How the frame's light is landed in the display's range")
    VKM_F(exposure, -8.0f, 8.0f, "Stops before the tonemap: +1 doubles the light, -1 halves it")
    VKM_F(autoExposure, "Adapt the exposure to the frame's brightness, as an eye does")
    VKM_F(exposureMinimum, -RenderSettings::MOST_EXPOSURE_STOPS, 4.0f, "The adapted stops' floor, before Exposure is added")
    VKM_F(exposureMaximum, -4.0f, RenderSettings::MOST_EXPOSURE_STOPS, "The adapted stops' ceiling, before Exposure is added")
    VKM_F(gradingLut, "A strip the frame is graded through after the tonemap; Neutral changes nothing")
    VKM_F(gradingStrength, 0.0f, 1.0f, "How much of the graded color replaces the frame's")
    VKM_F(msaaSamples, "Scene-pass MSAA; the post chain runs on the resolved buffer")
    VKM_F(renderScale, RenderSettings::MIN_RENDER_SCALE, RenderSettings::MAX_RENDER_SCALE, "The scene's resolution as a share of the viewport's; the UI stays sharp")
    VKM_F(textureAnisotropy, "Samples along a stretched footprint, so ground keeps its detail far off")
    VKM_F(gtao, "Ground-truth ambient occlusion, applied to the indirect light")
    VKM_F(bloom, "Bright light bleeds into its surroundings")
    VKM_F(ssr, "Screen-space reflections: glossy surfaces reflect what the screen shows")
    VKM_F(ssrHalfResolution, "A reflection ray every two by two pixels: cheaper, coarser where one lands")
    VKM_F(occlusionCulling, "Cull hidden geometry on the GPU; it pays only where the GPU bounds the frame")
    VKM_F(shadowResolution, "A held shadow layer's edge; the largest tile is half of it; costly to raise")
    VKM_F(softShadows, "A sun with a size filters what moves under it; off, one compare")
    VKM_F(probeResolution, "A reflection probe's cube face edge; memory and bake time grow with its square; changed, every probe bakes again")
VKM_REFLECT_END()
