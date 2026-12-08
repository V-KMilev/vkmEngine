#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "system/loading/loading_palette.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

struct TextureAsset;

/// What is around a preview's meshes, and what lights them.
enum class PreviewBackground : uint8_t {
    Dark,  ///< The studio, in the editor's own dark color.
    Gray,  ///< The studio, in a mid gray.
    Sky,   ///< The scene's baked sky and its sun. Dark until the sky is baked.

    Count
};

inline constexpr uint32_t PREVIEW_SHADE = LoadingPalette::SHADE;  ///< The loading screen's shade, at the edges of the Dark backdrop.

inline constexpr uint32_t CHECKER_DARK  = 0x4E4E54;  ///< One color of the checkerboard behind a transparent texture.
inline constexpr uint32_t CHECKER_LIGHT = 0x6E6E74;  ///< The other color.

/// The color @p rgb (0xRRGGBB, as the display shows it) with each channel from 0 to 1.
inline glm::vec3 displayRGB(uint32_t rgb) {
    return glm::vec3(
        static_cast<float>((rgb >> 16) & 0xFF),
        static_cast<float>((rgb >> 8) & 0xFF),
        static_cast<float>(rgb & 0xFF)
    ) / 255.0f;
}

/**
 * @brief How the editor frames and lights a preview.
 *
 * Distances are in framed distances (framedDistance), so that one framing suits any size.
 */
struct PreviewFraming {
    static constexpr float FIELD_DEGREES = 40.0f;  ///< The vertical field of view, in degrees.
    static constexpr float FILL          = 0.8f;   ///< The share of the picture's width or height that a framed box fills.
    static constexpr float FLAT          = 0.1f;   ///< A box lower than this share of its width counts as flat.
    static constexpr float FLAT_PITCH    = 35.0f;  ///< The angle above the horizon that a flat thing is seen from, in degrees.
    static constexpr float NEAREST       = 0.02f;  ///< The least distance of the eye, in framed distances.

    /**
     * @brief The axes of a view.
     *
     * right and up go across the picture, and back goes toward the eye.
     */
    struct Axes {
        glm::vec3 right;
        glm::vec3 up;
        glm::vec3 back;
    };

    float             yawDeg      = 30.0f;  ///< Around Y, in degrees from +Z.
    float             pitchDeg    = 18.0f;  ///< Above the horizon, in degrees.
    float             distance    = 1.0f;   ///< From the center of what is drawn, in framed distances.
    glm::vec2         pan{0.0f};            ///< How far the center is moved across the view, in framed distances.
    PreviewBackground background  = PreviewBackground::Dark;
    float             lightYawDeg = 0.0f;   ///< How far the studio's lights are turned around Y, in degrees.

    /**
     * @brief Set the view that a picture of @p box starts with.
     *
     * The backdrop and the lights stay as they are.
     *
     * @param box    The box around what is drawn.
     * @param framed The distance, in framed distances. 1 fits the box.
     */
    void frame(const Math::AABB& box, float framed);

    /**
     * @brief Write this framing into @p request: the camera, the lights, the backdrop and the sky.
     *
     * @param request Its width and height must be set.
     * @param box     The box around what it draws (previewBox).
     */
    void apply(PreviewRequest& request, const Math::AABB& box) const;

    /**
     * @brief The axes of a view.
     *
     * @param yawDeg   Around Y, in degrees from +Z.
     * @param pitchDeg Above the horizon, in degrees, between -90 and 90 but not those two.
     * @return The axes, each of length 1.
     */
    static Axes axes(float yawDeg, float pitchDeg);

    /**
     * @brief How far the eye is from the center of @p box when the box fills FILL of the picture, the same from every angle.
     *
     * @param box    The box around what is drawn.
     * @param aspect The picture's width divided by its height.
     * @return The distance. Never 0.
     */
    static float framedDistance(const Math::AABB& box, float aspect);

    /**
     * @brief The pitch that the picture of @p box starts with, higher for a flat thing.
     *
     * @param box The box around what is drawn.
     * @return In degrees above the horizon.
     */
    static float pitchFor(const Math::AABB& box);
};

/**
 * @brief The request for a texture's tile: the whole image over the checkerboard.
 *
 * @param key     The tile's preview key.
 * @param side    The tile's edge, in pixels.
 * @param texture The texture.
 * @param asset   Its asset, for the size of the image.
 * @return The request.
 */
TexturePictureRequest textureTile(
    uint64_t key,
    uint32_t side,
    TextureHandle texture,
    const TextureAsset& asset
);

} // namespace Vkm::Engine
