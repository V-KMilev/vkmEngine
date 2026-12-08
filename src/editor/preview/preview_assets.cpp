#include "preview/preview_assets.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <utility>

#include "engine_defaults.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr const char* SHAPE_FILES[] = {
    EngineShapes::SPHERE,
    EngineShapes::CUBE,
    EngineShapes::PLANE,
};  ///< In PreviewShape's order.

static_assert(std::size(SHAPE_FILES) == static_cast<size_t>(PreviewShape::Count), "a mesh for each shape");

// Read whole, because the preview is drawn in this frame.
template<typename Asset>
Handle<Asset> engineAsset(const std::string& name, ResourceManager& resources) {
    return loadAsset<Asset>(name, Loader::engine(resources).readingNow());
}

} // namespace

MeshHandle previewMesh(ResourceManager& resources, PreviewShape shape) {
    return engineAsset<MeshAsset>(AssetName::mesh(SHAPE_FILES[static_cast<size_t>(shape)], 0), resources);
}

MaterialHandle neutralPreviewMaterial(ResourceManager& resources) {
    return engineAsset<MaterialAsset>(EngineDefaults::Preview::CLAY, resources);
}

MaterialHandle bonePreviewMaterial(ResourceManager& resources) {
    return engineAsset<MaterialAsset>(EngineDefaults::Preview::BONE, resources);
}

Math::AABB previewBox(const ResourceManager& resources, const std::vector<PreviewDraw>& draws) {
    Math::AABB box = Math::AABB::empty();
    for (const PreviewDraw& draw : draws) {
        const MeshAsset* mesh = resources.tryGet(draw.mesh);
        if (!mesh || !mesh->bounds.valid()) continue;
        const Math::AABB placed = Math::transform(draw.model, mesh->bounds);
        box.expand(placed.min);
        box.expand(placed.max);
    }
    return box;
}

} // namespace Vkm::Engine
