#include "preview/preview_framing.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "base/math/axes.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

namespace {

constexpr float TILE_CHECKS = 8.0f;  ///< Squares of the checkerboard along the longer side of the image.

const PreviewBackdrop DARK{displayRGB(PREVIEW_SHADE), {0.140f, 0.146f, 0.168f}, {0.150f, 0.156f, 0.176f}};
const PreviewBackdrop GRAY{{0.380f, 0.380f, 0.390f}, {0.470f, 0.470f, 0.480f}, {0.500f, 0.500f, 0.510f}};

LightData directional(const glm::vec3& travel, const glm::vec3& color, float intensity) {
    LightData light{};
    light.type      = LightType::Directional;
    light.color     = color;
    light.intensity = intensity;
    light.direction = glm::normalize(travel);
    light.shadows   = LightShadows::None;
    return light;
}

// The view looks from +X and +Z, so its left is toward -X and +Z.
const std::vector<LightData>& studioLights() {
    static const std::vector<LightData> s_lights = {
        directional({ 0.32f, -0.70f, -0.65f}, {1.00f, 0.97f, 0.93f}, 1.9f),   // Key: from the upper left, in front.
        directional({-0.94f, -0.15f, -0.03f}, {0.82f, 0.88f, 1.00f}, 0.70f),  // Fill: low, from the right.
        directional({ 0.17f, -0.50f,  0.89f}, {1.00f, 0.98f, 0.95f}, 2.4f),   // Rim: high, from behind.
    };
    return s_lights;
}

} // namespace

void PreviewFraming::frame(const Math::AABB& box, float framed) {
    const PreviewFraming start;
    yawDeg   = start.yawDeg;
    pitchDeg = pitchFor(box);
    distance = framed;
    pan      = start.pan;
}

void PreviewFraming::apply(PreviewRequest& request, const Math::AABB& box) const {
    const float aspect = static_cast<float>(request.width) / static_cast<float>(request.height);
    glm::vec3 center(0.0f);
    float radius = 1.0f;
    float framed = 1.0f;
    if (box.valid()) {
        center = box.center();
        radius = std::max(0.001f, glm::length(box.max - box.min) * 0.5f);
        framed = framedDistance(box, aspect);
    }

    // The near and far planes hold the whole box from any angle.
    const Axes view = axes(yawDeg, pitchDeg);
    const glm::vec3 aim = center + (view.right * pan.x + view.up * pan.y) * framed;
    const float dist = std::max(NEAREST, distance) * framed;
    const glm::vec3 eye = aim + view.back * dist;
    const glm::mat4 projection = glm::perspective(
        glm::radians(FIELD_DEGREES),
        aspect,
        std::max(0.001f * radius, dist - radius * 2.0f),
        dist + radius * 4.0f
    );
    request.camera = CameraData::from(glm::lookAt(eye, aim, view.up), projection, eye);

    request.lights = studioLights();
    if (lightYawDeg != 0.0f) {
        const glm::mat3 swing(glm::rotate(glm::mat4(1.0f), glm::radians(lightYawDeg), Math::WORLD_UP));
        for (LightData& light : request.lights) light.direction = glm::normalize(swing * light.direction);
    }
    request.backdrop = background == PreviewBackground::Gray ? GRAY : DARK;
    request.sky      = background == PreviewBackground::Sky;
}

PreviewFraming::Axes PreviewFraming::axes(float yawDeg, float pitchDeg) {
    const float yaw   = glm::radians(yawDeg);
    const float pitch = glm::radians(pitchDeg);
    Axes view;
    view.back  = glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
    view.right = glm::normalize(glm::cross(Math::WORLD_UP, view.back));
    view.up    = glm::cross(view.back, view.right);
    return view;
}

float PreviewFraming::framedDistance(const Math::AABB& box, float aspect) {
    const PreviewFraming start;
    const Axes view = axes(start.yawDeg, start.pitchDeg);
    const float down   = std::tan(glm::radians(FIELD_DEGREES * 0.5f)) * FILL;
    const float across = down * aspect;
    const glm::vec3 half = box.halfExtent();
    float stand = 0.0f;
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 signs(
            (corner & 1) ? 1.0f : -1.0f,
            (corner & 2) ? 1.0f : -1.0f,
            (corner & 4) ? 1.0f : -1.0f
        );
        const glm::vec3 point = half * signs;
        const float     ahead = glm::dot(point, view.back);
        stand = std::max(stand, ahead + std::abs(glm::dot(point, view.right)) / across);
        stand = std::max(stand, ahead + std::abs(glm::dot(point, view.up)) / down);
    }
    return std::max(stand, 1e-4f);
}

float PreviewFraming::pitchFor(const Math::AABB& box) {
    const glm::vec3 half = box.halfExtent();
    return half.y < FLAT * std::max(half.x, half.z) ? FLAT_PITCH : PreviewFraming{}.pitchDeg;
}

TexturePictureRequest textureTile(
    uint64_t key,
    uint32_t side,
    TextureHandle texture,
    const TextureAsset& asset
) {
    // The longer side of the image fits the tile.
    const glm::vec2 texels(static_cast<float>(asset.params.width), static_cast<float>(asset.params.height));
    const glm::vec2 size = glm::max(texels, glm::vec2(1.0f));
    const glm::vec2 fit  = size / std::max(size.x, size.y);

    TexturePictureRequest request;
    request.key        = key;
    request.width      = side;
    request.height     = side;
    request.texture    = texture;
    request.rect       = glm::vec4(glm::vec2(0.5f) - 0.5f / fit, glm::vec2(0.5f) + 0.5f / fit);
    request.checks     = fit * TILE_CHECKS;
    request.checkDark  = displayRGB(CHECKER_DARK);
    request.checkLight = displayRGB(CHECKER_LIGHT);
    request.around     = glm::vec4(DARK.edge, 1.0f);
    return request;
}

} // namespace Vkm::Engine
