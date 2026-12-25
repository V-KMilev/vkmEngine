#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/core/gl.h"

#include "resource/asset/material_asset.h"

#include "frame/draw/gl_draw_list.h"

namespace Vkm::OpenGL {
    class StreamRing;
}

namespace Vkm::Engine {

class GLAssetMirror;
struct RenderObjects;

/**
 * @brief Turn the winding for a draw that is mirrored.
 *
 * @param mirrored Whether the draw's instances are mirrored; false turns nothing.
 * @return The winding to put back after the draw.
 */
GLenum turnForMirror(bool mirrored);

/// Which of an object's meshes a build draws.
enum class MeshOf {
    Level,  ///< The level of detail the cull picked for the eye (ObjectDraw::mesh), whole.
    /// As the eye sees it (RenderObjects::fades): Level on the samples its fade leaves it, and across a hand-over the next level on the rest.
    Eye,
    Base    ///< The mesh it was given (RenderObjects::bases), for bakes of its shape.
};

/// What a build reads, and where its list goes up.
struct BatchSource {
    const RenderObjects&     objects;  ///< The objects a list indexes.
    const GLAssetMirror&     mirror;   ///< GPU mirror the mesh and material handles resolve against.
    Vkm::OpenGL::StreamRing& stream;   ///< GLFrameContext::stream.
    uint32_t                 bones;    ///< Matrices in the frame's palette; 0 when nothing is posed, so nothing draws skinned.
};

/**
 * @brief One multi-draw: consecutive runs that share a program, a material and a page of the mesh pool.
 *
 * Its `count` commands start at `first` in the batcher's list.
 */
struct InstanceDraw {
    const GLMesh*  mesh     = nullptr;  ///< The first run's mesh; every run's shares its page (GLMesh::page).
    MaterialHandle material;
    uint32_t       first    = 0;
    uint32_t       count    = 0;

    bool           skinned  = false;  ///< Through the skinned program: a skinned mesh, posed this frame.

    bool           mirrored = false;  ///< Its instances' transforms mirror them, so it draws with the front face turned.

    bool           water    = false;  ///< Drawn as water (ObjectDraw::water); a posed run never is.
};

/**
 * @brief Groups a list of objects into instanced draws, runs merged wherever nothing need be bound between them.
 *
 * The caller binds the frame's GLObjectBuffer, and a build's draws are valid until the next build.
 */
class GLInstanceBatcher {
    public:
        GLInstanceBatcher()  = default;
        ~GLInstanceBatcher() = default;

        GLInstanceBatcher(const GLInstanceBatcher& other) = delete;
        GLInstanceBatcher& operator=(const GLInstanceBatcher& other) = delete;

        GLInstanceBatcher(GLInstanceBatcher && other) = delete;
        GLInstanceBatcher& operator=(GLInstanceBatcher && other) = delete;

    public:
        /**
         * @brief Sort by program, winding, material and mesh, and merge identical instances, for buckets drawn in any order.
         *
         * @param list    Indices of the objects to batch.
         * @param source  What the build reads.
         * @param meshes  Eye and Base only for objects the cull wrote.
         * @return The draws, in batch order.
         */
        const std::vector<InstanceDraw>& buildGrouped(
            const std::vector<uint32_t>& list,
            const BatchSource& source,
            MeshOf meshes = MeshOf::Level
        );

        /**
         * @brief One instance per run, farthest from @p eye first by the middle of each object's box, for blending.
         *
         * @param list    Indices of the objects to batch.
         * @param source  What the build reads.
         * @param eye     Where the view is seen from, in world space.
         * @param meshes  Level or Eye; a next level follows the one it fades from.
         * @return The draws, in draw order.
         */
        const std::vector<InstanceDraw>& buildBackToFront(
            const std::vector<uint32_t>& list,
            const BatchSource& source,
            const glm::vec3& eye,
            MeshOf meshes = MeshOf::Level
        );

        /**
         * @brief Submit one draw as one multi-draw.
         *
         * A mirrored draw turns the front face and puts it back.
         *
         * @param draw One of draws().
         */
        void draw(const InstanceDraw& draw) const;

        /**
         * @brief The draws of the last build, for a pass that did not build them.
         *
         * @return Valid until the next build.
         */
        const std::vector<InstanceDraw>& draws() const { return m_draws; }

        /// The instances and commands the draws slice, from the most recent build*().
        const GLDrawList& list() const { return m_list; }

    private:
        /**
         * @brief One instance's key in the sort.
         *
         * Equal keys are identical draws.
         */
        struct SortKey {
            uint64_t key      = 0;
            uint32_t instance = 0;  ///< Its object, and how it fades (INSTANCE_OBJECT_BITS).

            bool operator==(const SortKey& other) const {
                return key == other.key && instance == other.instance;
            }
        };

        /// What a run draws with: everything its draw shares but the commands.
        struct RunKind {
            const GLMesh*  mesh     = nullptr;
            MaterialHandle material;
            bool           skinned  = false;
            bool           mirrored = false;
            bool           water    = false;
        };

        /**
         * @brief Start a build: drop the last one.
         *
         * @param list Indices of the objects about to be batched.
         * @return False when @p list is empty.
         */
        bool beginBuild(const std::vector<uint32_t>& list);

        /**
         * @brief Key every instance @p list draws, and sort the keys into m_keys, unless they are last build's.
         *
         * @param list   Indices of the objects to batch.
         * @param source What the build reads.
         * @param meshes Which of each object's meshes is drawn.
         */
        void sortKeys(const std::vector<uint32_t>& list, const BatchSource& source, MeshOf meshes);

        /// Lay m_keys' instances out in runs of equal keys, a command a run.
        void addRuns(const BatchSource& source, MeshOf meshes);

        /// Fill m_farthestFirst with the objects of @p list, as buildBackToFront() orders them.
        void sortByDistance(
            const std::vector<uint32_t>& list,
            const RenderObjects& objects,
            const glm::vec3& eye
        );

        /**
         * @brief Close a run: write its command, and join it to the last draw or start the next.
         *
         * @param kind  What the run draws with.
         * @param first Where its instances start in the list.
         * @param count How many it has.
         */
        void addRun(const RunKind& kind, uint32_t first, uint32_t count);

    private:
        std::vector<InstanceDraw> m_draws;
        std::vector<SortKey>      m_keys;    ///< m_listed, sorted.
        std::vector<SortKey>      m_listed;  ///< The last build's keys in list order; a build keyed alike keeps m_keys.
        std::vector<SortKey>      m_keying;  ///< This build's keys in list order.

        std::vector<std::optional<SortKey>> m_handOvers;  ///< Each listed object's key for the next level of its hand-over, kept apart while the keys are made on several threads.
        GLDrawList                          m_list;

        std::vector<std::pair<float, uint32_t>> m_farthestFirst;  ///< A back-to-front build's objects in draw order, each after its distance from the eye, squared.
};

} // namespace Vkm::Engine
