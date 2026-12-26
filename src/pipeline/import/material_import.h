#pragma once

#include <string>
#include <vector>

#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Make a PBR material from each set of images in a folder (IMAGE_EXTENSIONS).
 *
 * The last word in a name that `MAP_WORDS` lists says which map the image is, and what stands before it, in lower case, is the name of its set. A folder holds several sets when two of its images are the same map of sets with different names. An image that has the name of a set, such as "metal01" beside "metal01_metalness", is a picture of it and no map. Of two images of a set for one map, the one with the earlier word in `MAP_WORDS` is taken. The log names each image that is left out.
 *
 * The material of the only set gets the name of a `.material` file beside the folder (`<folder>.material`), and that of one of several the name of a file in it (`<folder>/<set>.material`). Save writes that file. A material whose file is there already, or that is loaded, is returned as it is.
 *
 * @param folderPath The folder with the images.
 * @param resourceManager The manager to add the materials to.
 * @return The materials, sorted by the name of the set. Empty, after logging why, when the folder does not exist, has no image that is named for a map, or its `.material` cannot be read.
 */
std::vector<MaterialHandle> loadMaterialsFromFolder(const std::string& folderPath, ResourceManager& resourceManager);

} // namespace Vkm::Engine
