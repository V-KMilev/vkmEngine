#include "core/frame/tick_hold.h"

#include "ecs/component/landscape/water.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

bool ticksWait(const Scene& scene, const ResourceManager& resources) {
    bool waits = false;
    const auto decoding = [&](const MeshHandle& mesh) {
        const MeshAsset* asset = resources.tryGet(mesh);
        return asset && asset->loading;
    };
    scene.forEach<Collider>([&](EntityId, const Collider& collider) {
        for (const ColliderPart& part : collider.parts) {
            if (part.shape != ColliderShape::Mesh) continue;
            waits = waits || decoding(part.mesh) || !colliderPartBuilt(scene, part);
        }
    });
    scene.forEach<Water, Mesh>([&](EntityId, const Water&, const Mesh& mesh) { waits = waits || decoding(mesh.mesh); });
    return waits;
}

} // namespace Vkm::Engine
