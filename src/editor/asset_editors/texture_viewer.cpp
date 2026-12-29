#include "asset_editors/texture_viewer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

#include <imgui.h>

#include "base/fnv1a.h"
#include "base/reflect/enum_names.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "preview/picture_image.h"
#include "preview/preview_cache.h"
#include "preview/preview_framing.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "resource/asset/texture_params.h"
#include "system/render/editor_render_hooks.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr float CHECKER = 12.0f;  ///< The side of a square of the checkerboard, in design pixels.

constexpr float CHANNEL_BUTTON = 36.0f;  ///< The width of a channel's button, in design pixels.

constexpr float LEAST_ZOOM = 1.0f / 64.0f;  ///< In screen coordinates per texel.
constexpr float MOST_ZOOM  = 64.0f;

constexpr const char* CHANNELS[]     = {"R", "G", "B", "A"};  ///< From red to alpha, as CHANNEL_TIPS.
constexpr const char* CHANNEL_TIPS[] = {
    "Show or hide red",
    "Show or hide green",
    "Show or hide blue",
    "Show or hide its transparency: hidden, the image shows opaque"
};

uint64_t stampOf(const TexturePictureRequest& req, uint64_t version) {
    const float view[] = {
        req.rect.x,
        req.rect.y,
        req.rect.z,
        req.rect.w,
        req.checks.x,
        req.checks.y,
        static_cast<float>(req.width),
        static_cast<float>(req.height),
        req.channels[0] ? 1.0f : 0.0f,
        req.channels[1] ? 1.0f : 0.0f,
        req.channels[2] ? 1.0f : 0.0f,
        req.channels[3] ? 1.0f : 0.0f
    };
    return fnv1a64Bytes(view, sizeof(view), version);
}

void showTexel(glm::vec2 lowest, glm::vec2 texels, float zoom, float scale) {
    const ImGuiIO& io = ImGui::GetIO();
    const glm::vec2 cursor = (glm::vec2(io.MousePos.x, io.MousePos.y) - lowest) / zoom;
    if (cursor.x < 0.0f || cursor.y < 0.0f || cursor.x >= texels.x || cursor.y >= texels.y) return;
    ImGui::SetTooltip(
        "Texel %d, %d at %.0f%%\nWheel to zoom, drag to pan, double-click to fit",
        static_cast<int>(cursor.x),
        static_cast<int>(cursor.y),
        static_cast<double>(zoom * scale * 100.0f)
    );
}

} // namespace

TextureViewer::TextureViewer(StorageIndex key)
    : AssetEditor(AssetType::Texture, key)
{}

const Resource* TextureViewer::asset(const ResourceManager& resources) const {
    return resources.tryGet(TextureHandle{key()});
}

void TextureViewer::draw(EditorContext& ec) {
    const auto view = [&] {
        const ImVec2 inside = ImGui::GetContentRegionAvail();
        drawPicture(ec, glm::vec2(inside.x, inside.y));
    };
    viewAndDetails(view, [&] { drawDetails(ec); });
}

void TextureViewer::drawPicture(EditorContext& ec, glm::vec2 room) {
    const float least = EditorStyle::px(EditorStyle::LEAST_PICTURE);
    if (room.x < least || room.y < least) return;
    const ResourceManager& resources = ec.frame.resources;
    const TextureAsset& texture = resources.get(TextureHandle{key()});
    const glm::vec2 texels(
        static_cast<float>(std::max(texture.params.width, 1u)),
        static_cast<float>(std::max(texture.params.height, 1u))
    );

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImGuiButtonFlags buttons = ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle;
    ImGui::InvisibleButton("##picture", ImVec2(room.x, room.y), buttons);
    const bool hovered = ImGui::IsItemHovered();
    const glm::vec2 middle(origin.x + room.x * 0.5f, origin.y + room.y * 0.5f);
    const float zoom = steer(middle, std::min(room.x / texels.x, room.y / texels.y), hovered);

    // The rect is the image's UV at the corners of the room. V is turned over, because the rows are stored from the bottom up.
    const ImVec2    corner(origin.x + room.x, origin.y + room.y);
    const glm::vec2 drawn  = texels * zoom;
    const glm::vec2 lowest = middle + m_offset - drawn * 0.5f;
    const glm::vec2 from   = (glm::vec2(origin.x, origin.y) - lowest) / drawn;
    const glm::vec2 to     = (glm::vec2(corner.x, corner.y) - lowest) / drawn;
    const float scale = ec.frame.framebufferScale();

    TexturePictureRequest req;
    req.key        = PreviewCache::viewportKey(AssetType::Texture, key());
    req.width      = static_cast<uint32_t>(std::max(1L, std::lround(room.x * scale)));
    req.height     = static_cast<uint32_t>(std::max(1L, std::lround(room.y * scale)));
    req.texture    = TextureHandle{key()};
    req.rect       = glm::vec4(from.x, 1.0f - to.y, to.x, 1.0f - from.y);
    req.channels   = glm::bvec4(m_channels[0], m_channels[1], m_channels[2], m_channels[3]);
    req.checks     = drawn / EditorStyle::px(CHECKER);
    req.checkDark  = displayRGB(CHECKER_DARK);
    req.checkLight = displayRGB(CHECKER_LIGHT);

    const uint64_t stamp = stampOf(req, texture.version());
    const GpuTextureId picture = texture.loading ? 0 : ec.previews.textureViewport(resources, req, stamp);
    if (picture) addPicture(ImGui::GetWindowDrawList(), picture, {origin, corner}, EditorStyle::WHITE_U32);
    if (hovered && !ImGui::IsItemActive()) showTexel(lowest, texels, zoom, scale);
}

float TextureViewer::steer(glm::vec2 middle, float fit, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    float zoom = m_zoom > 0.0f ? m_zoom : fit;
    if (hovered && io.MouseWheel != 0.0f) {
        // The texel under the cursor stays there.
        const float next = std::clamp(zoom * std::pow(EditorStyle::ZOOM_STEP, io.MouseWheel), LEAST_ZOOM, MOST_ZOOM);
        const glm::vec2 cursor = glm::vec2(io.MousePos.x, io.MousePos.y) - middle;
        m_offset = cursor + (m_offset - cursor) * (next / zoom);
        zoom     = next;
        m_zoom   = next;
    }
    if (ImGui::IsItemActive()) m_offset += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        m_zoom   = 0.0f;
        m_offset = glm::vec2(0.0f);
        zoom     = fit;
    }
    return zoom;
}

void TextureViewer::drawDetails(EditorContext& ec) {
    const TextureAsset& texture = ec.frame.resources.get(TextureHandle{key()});
    const TextureParams& params = texture.params;

    sectionLabel("Image");
    char line[96];
    if (texture.loading) {
        factRow("Size", "Decoding...");
    } else {
        std::snprintf(line, sizeof(line), "%u x %u", params.width, params.height);
        factRow("Size", line);
    }
    std::snprintf(line, sizeof(line), "%u", channelsOf(params.internalFormat));
    factRow("Channels", line);
    factRow("Holds", Reflect::enumName(texture.usage()));
    factRow("Stored", isCompressedFormat(params.internalFormat) ? "Block-compressed" : "Uncompressed");
    std::snprintf(line, sizeof(line), "%u", params.mipLevels);
    factRow("Mip levels", line);
    const double megabytes = static_cast<double>(texture.pixelData.size()) / (1024.0 * 1024.0);
    std::snprintf(line, sizeof(line), "%.2f MB", megabytes);
    factRow("In memory", line);

    ImGui::Spacing();
    sectionLabel("Show");
    for (size_t c = 0; c < std::size(CHANNELS); ++c) {
        if (c > 0) ImGui::SameLine();
        const bool shown = m_channels[c];
        if (shown) ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::ACCENT_TINT);
        if (shown) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::ACCENT);
        if (ImGui::Button(CHANNELS[c], ImVec2(EditorStyle::px(CHANNEL_BUTTON), 0.0f))) m_channels[c] = !shown;
        if (shown) ImGui::PopStyleColor(2);
        itemTip("%s", CHANNEL_TIPS[c]);
    }
    if (ImGui::Button("Fit", ImVec2(-1.0f, 0.0f))) {
        m_zoom   = 0.0f;
        m_offset = glm::vec2(0.0f);
    }
    // One texel for each pixel of the framebuffer.
    if (ImGui::Button("Actual size", ImVec2(-1.0f, 0.0f))) {
        m_zoom   = 1.0f / ec.frame.framebufferScale();
        m_offset = glm::vec2(0.0f);
    }
}

} // namespace Vkm::Engine
