#pragma once

#include <filesystem>
#include <string>

#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

class AssetFolder;

/**
 * @brief An image by its name in its folder, for a screen that shows before any world holds assets: the splash's and the loading screen's.
 *
 * Named, not loaded: the backend reads it.
 */
struct NamedImage {
    AssetFolder* folder = nullptr;  ///< Null with no name.
    std::string  name;              ///< Empty for none.
    TextureUse   use;

    std::filesystem::file_time_type written{};  ///< When its file was written, where a new one is to be read; another time makes it another image.

    bool operator==(const NamedImage& other) const {
        return folder == other.folder && name == other.name && use == other.use && written == other.written;
    }
    bool operator!=(const NamedImage& other) const { return !(*this == other); }
};

} // namespace Vkm::Engine
