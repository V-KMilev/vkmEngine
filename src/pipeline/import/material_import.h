#pragma once

#include <string>

#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Make a PBR material from a folder of images (IMAGE_EXTENSIONS).
 *
 * The last word in a name that `MAP_WORDS` lists says which map the image is. Of two images for one map, the one with the earlier word in `MAP_WORDS` is taken, and with the same word the one whose set has the shorter name. The log names each image that is left out.
 *
 * The material gets the name of a `.material` file beside the folder (`<folder>.material`), and Save writes that file. A folder that is already loaded gives the same material.
 *
 * @param folderPath The folder with the images.
 * @param resourceManager The manager to add the material to.
 * @return The material; invalid when the folder does not exist or has no image that is named for a map.
 */
MaterialHandle loadMaterialFromFolder(const std::string& folderPath, ResourceManager& resourceManager);

} // namespace Vkm::Engine
