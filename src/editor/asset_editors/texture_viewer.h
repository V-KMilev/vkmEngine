#pragma once

#include <glm/glm.hpp>

#include "asset_editors/asset_editor.h"

namespace Vkm::Engine {

/**
 * @brief The editor of a texture: the texture at any zoom, over a checkerboard where it is transparent.
 */
class TextureViewer : public AssetEditor {
    public:
        /**
         * @brief A viewer of a texture.
         *
         * @param key The texture handle's key.
         */
        explicit TextureViewer(StorageIndex key);
        ~TextureViewer() override = default;

        TextureViewer(const TextureViewer& other) = delete;
        TextureViewer& operator=(const TextureViewer& other) = delete;

        TextureViewer(TextureViewer && other) = delete;
        TextureViewer& operator=(TextureViewer && other) = delete;

    public:
        const Resource* asset(const ResourceManager& resources) const override;
        void            draw(EditorContext& ec) override;

    private:
        /// Draw the texture at its zoom, and handle the mouse over it.
        void drawPicture(EditorContext& ec, glm::vec2 room);

        /**
         * @brief Zoom, pan or fit the image by the mouse.
         *
         * The room must be the item that was just drawn.
         *
         * @param middle  The middle of the room, in screen pixels.
         * @param fit     The zoom at which the whole image fits in the room.
         * @param hovered Whether the pointer is in the room.
         * @return The zoom to draw at.
         */
        float steer(glm::vec2 middle, float fit, bool hovered);

        /// Draw the image's facts and the channel buttons.
        void drawDetails(EditorContext& ec);

    private:
        float     m_zoom        = 0.0f;                      ///< In screen coordinates per texel. 0 fits the image in the room.
        glm::vec2 m_offset{0.0f};                            ///< From the middle of the room to the middle of the image, in screen coordinates.
        bool      m_channels[4] = {true, true, true, true};  ///< Red, green, blue and alpha. Without alpha, the image is opaque.
};

} // namespace Vkm::Engine
