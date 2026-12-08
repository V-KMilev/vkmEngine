#pragma once

#include <cstdint>
#include <string>

#include "io/asset/asset_loader.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

/**
 * @brief The texture a setting names, such as the sky's image or the grading strip, as the frame's graph holds it.
 *
 * Looked up again when the name or the graph changes, and loaded into the graph if it holds none.
 */
class NamedTexture {
    public:
        /**
         * @brief The texture @p name names read as @p use, loaded into @p resources if it holds none.
         *
         * @param name      The setting's value; empty is none.
         * @param use       How the setting reads it.
         * @param resources The frame's graph.
         * @return The texture; none for an empty name, or, logged once, for a name nothing serves.
         */
        TextureHandle follow(const std::string& name, const TextureUse& use, ResourceManager& resources) {
            // A handle an edit removed is looked up again.
            const bool held = !m_handle || resources.tryGet(m_handle) != nullptr;
            if (name == m_name && resources.epoch() == m_epoch && held) return m_handle;
            m_name   = name;
            m_epoch  = resources.epoch();
            m_handle = name.empty() ? TextureHandle{} : loadTexture(name, use, resources);
            return m_handle;
        }

    private:
        std::string   m_name;
        uint64_t      m_epoch = 0;
        TextureHandle m_handle;
};

} // namespace Vkm::Engine
