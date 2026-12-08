#pragma once

#include <string>

#include "resource/asset/material_asset.h"
#include "resource/handle.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Make a PBR material from a folder of images (IMAGE_EXTENSIONS), which are recognized by the words in their names that `findMaps` lists.
 *
 * The material gets the name of a `.material` file beside the folder (`<folder>.material`), and Save writes that file. A folder that is already loaded gives the same material.
 *
 * @param folderPath The folder with the images.
 * @param resourceManager The manager to add the material to.
 * @return The material; invalid when the folder does not exist.
 */
MaterialHandle loadMaterialFromFolder(const std::string& folderPath, ResourceManager& resourceManager);

} // namespace Vkm::Engine
