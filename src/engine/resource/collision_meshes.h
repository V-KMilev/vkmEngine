#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <tuple>

#include <glm/glm.hpp>

#include "vkm_physics/collision/height_grid.h"
#include "vkm_physics/collision/triangle_mesh.h"

#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief The collision shapes made from assets: a set of triangles for each mesh at each scale, and a height grid, its ground, for each terrain.
 *
 * Every collider that names the same one shares it.
 *
 * A mesh's triangles are built on the thread pool, and until collectBuilds() takes the result on the main thread, a collider uses the last set built, or none. A terrain's ground is built at once.
 */
class CollisionMeshes {
    public:
        CollisionMeshes()  = default;
        ~CollisionMeshes() = default;

        CollisionMeshes(const CollisionMeshes& other) = delete;
        CollisionMeshes& operator=(const CollisionMeshes& other) = delete;

        CollisionMeshes(CollisionMeshes && other) = delete;
        CollisionMeshes& operator=(CollisionMeshes && other) = delete;

    public:
        /**
         * @brief Request the triangles of a mesh as it is now, and the tree over them.
         *
         * They are wound to face out, also under a mirroring scale, and one that names a vertex the mesh lacks is left out.
         *
         * @param resources The manager that holds @p mesh.
         * @param mesh      A handle that names none requests nothing, and neither does a mesh that is still decoding.
         * @param scale     The scale to build into the triangles. A collider's Transform scale is not applied here.
         */
        void request(const ResourceManager& resources, MeshHandle mesh, const glm::vec3& scale);

        /**
         * @brief Request the ground of a terrain as it is now, its heights centered on its entity.
         *
         * After a change, only the regions that the terrain's commits name are written again, or the whole grid when they name none (Resource::changedSince).
         *
         * @param resources The manager that holds @p terrain.
         * @param terrain   A handle that names none requests nothing. A terrain with a fault (findTerrainFault) gets no ground, and the log says why.
         */
        void request(const ResourceManager& resources, TerrainHandle terrain);

        /// Whether a set for @p mesh at @p scale is being built, or built and not yet collected.
        bool isBuilding(MeshHandle mesh, const glm::vec3& scale) const;

        /**
         * @brief The set last collected for @p mesh at @p scale.
         *
         * Null when there is none, or when it has no triangle.
         */
        const Physics::TriangleMesh* find(MeshHandle mesh, const glm::vec3& scale) const;

        /// The ground last built for @p terrain; null when there is none.
        const Physics::HeightGrid* find(TerrainHandle terrain) const;

        /// Take each finished build, also one whose mesh has changed since: the next request() starts another.
        void collectBuilds();

        /// Drop every set and every ground that was not requested since the last call.
        void dropUnrequested();

    private:
        /// What a set is built from: a mesh at a scale.
        struct Source {
            uint64_t  handle = 0;
            glm::vec3 scale  = glm::vec3(1.0f);

            bool operator<(const Source& other) const {
                return std::tie(handle, scale.x, scale.y, scale.z)
                    < std::tie(other.handle, other.scale.x, other.scale.y, other.scale.z);
            }
        };

        /**
         * @brief The asset and version that a set or a ground was built from.
         *
         * Another asset under a reused handle compares as different.
         */
        struct Made {
            uint64_t uid     = 0;  ///< Resource::uid; 0 for none.
            uint64_t version = 0;  ///< Resource::version.

            bool operator==(const Made& other) const { return uid == other.uid && version == other.version; }
        };

        /// A set that is being built off the frame.
        struct Build;

        /// One set of triangles, and the state of its requests.
        struct Built {
            Physics::TriangleMesh  triangles;              ///< The set last collected, which colliders use.
            Made                   made;                   ///< What `triangles` was built from; its uid is 0 until the first set is collected.
            std::shared_ptr<Build> building;               ///< Null when none is under way. There is at most one at a time.
            bool                   requestedSince = true;  ///< Since the last dropUnrequested().
        };

        /// One terrain's ground, which colliders on it use.
        struct Ground {
            Physics::HeightGrid grid;                   ///< As the terrain had it at its last request.
            Made                made;                   ///< What the terrain was at its last request.
            uint32_t            resolution     = 0;     ///< Grid points a side; 0 for a terrain with a fault, which has no grid.
            float               spacing        = 0.0f;  ///< Meters between neighboring points.
            bool                requestedSince = true;  ///< Since the last dropUnrequested().
        };

    private:
        /// The handle with @p key, as one number.
        static uint64_t handleOf(const StorageIndex& key) {
            return (uint64_t(key.generation) << 32) | key.index;
        }

    private:
        std::map<Source, Built>    m_built;
        std::map<uint64_t, Ground> m_grounds;  ///< By handleOf() of the terrain.
};

/**
 * @brief How many of a mesh's triangles a collider made from it uses: those whose three corners are all vertices of the mesh.
 *
 * @param mesh The mesh to count in.
 * @return The count; 0 when the mesh has no such triangle.
 */
size_t collidableTriangleCount(const MeshAsset& mesh);

} // namespace Vkm::Engine
