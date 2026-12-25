#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

/**
 * @brief The settings with which a file is read, where they are not the defaults.
 *
 * They are in the file `<file>.import` beside it (docs/pipeline/importing.md, "The files beside the art").
 */
struct ImportSettings {
    /**
     * @brief The settings of one animation clip.
     */
    struct Clip {
        std::string             rig;      ///< The rig's name, such as `mannequin.glb:skeleton`, for a file that has only animations. Empty for the rig in the clip's own file.
        std::vector<ClipMarker> markers;
    };

    TextureWrapMode       wrap     = TextureWrapMode::Repeat;      ///< For an image, on both axes.
    TextureFilterOverride filter   = TextureFilterOverride::None;  ///< For an image.
    bool                  mips     = true;                         ///< Whether an image has mip levels.
    bool                  compress = true;                         ///< Whether an 8-bit image is stored block-compressed.

    std::map<std::string, std::vector<float>> lods;   ///< The levels of detail by the part that they are made from, such as `mesh0` or `mesh0:lod1`. Each number is the share of that part's triangles to keep, and number n, counted from 1, makes `<part>:lod<n>`.
    std::map<std::string, Clip>               clips;  ///< By part, such as `clip0`.

    /**
     * @brief Read the `.import` beside @p file.
     *
     * A setting that is not in it has its default.
     *
     * An unknown key and a value of the wrong type are reported with the file's name, and the default is used.
     *
     * @param file The file that the settings are for.
     * @param said False reports nothing, for a read after the cook that reported it.
     * @return The settings; all defaults when there is no `.import`.
     */
    static ImportSettings of(const std::filesystem::path& file, bool said = true);

    /**
     * @brief Read the settings from @p json, as of() does.
     *
     * @p file is the name to use in a report; empty reports nothing.
     */
    static ImportSettings fromJson(const nlohmann::json& json, const std::string& file);

    /// The content of an `.import` file, with every setting that is not the default.
    nlohmann::json toJson() const;

    /**
     * @brief Write the settings as the `.import` of @p file.
     *
     * When all of them are the defaults, delete it instead.
     *
     * @param file The file that the settings are for.
     * @return False when that failed, which is logged. A `.import` that does not parse is left as it is.
     */
    bool writeFor(const std::filesystem::path& file) const;
};

} // namespace Vkm::Engine
