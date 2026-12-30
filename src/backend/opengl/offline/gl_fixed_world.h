#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "offline/gl_shaded_region.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

class GLAssetMirror;
struct RenderObjects;

/**
 * @brief The fixed meshes (ObjectDraw::fixed) as the bakes see them: digests of them, and whether their assets are up.
 *
 * A digest is a sum of each object's share, so a frame that follows on from the last goes over only the objects it names.
 */
class GLFixedWorld {
    public:
        /// How much of a material a digest is of.
        enum class Reads : uint8_t {
            Looks,  ///< All it draws (GLMaterial::look), and the color it is drawn in (ObjectDraw::color).
            Cuts,   ///< What cuts a caster's shadow (GLMaterial::cut), and whether it is opaque.
        };

    public:
        GLFixedWorld()  = default;
        ~GLFixedWorld() = default;

        GLFixedWorld(const GLFixedWorld& other) = delete;
        GLFixedWorld& operator=(const GLFixedWorld& other) = delete;

        GLFixedWorld(GLFixedWorld && other) = delete;
        GLFixedWorld& operator=(GLFixedWorld && other) = delete;

    public:
        /**
         * @brief Takes the fixed meshes as the frame has them, before any digest is asked for.
         *
         * @param objects The frame's objects.
         * @param mirror  The copies of their meshes and materials.
         */
        void follow(const RenderObjects& objects, const GLAssetMirror& mirror);

        /**
         * @brief The digest of every fixed mesh.
         *
         * @param reads How much of the materials it is of.
         * @return Equal for the same fixed world, whatever the objects' indices and order.
         */
        uint64_t digest(Reads reads) const;

        /**
         * @brief The digest of the fixed meshes whose box meets a region.
         *
         * @param region World box. Kept while it is asked about in every frame; a new one goes over every object.
         * @param reads  How much of the materials it is of.
         * @return Equal for the same fixed world there, whatever the objects' indices and order.
         */
        uint64_t digest(const Math::AABB& region, Reads reads) const;

        /// Whether no asset of a fixed mesh is still coming (GLAssetMirror::isComing).
        bool isUp() const { return !m_coming; }

        /**
         * @brief Whether no asset of the fixed meshes in a region is still coming.
         *
         * @param region World box.
         * @return So too for an empty region.
         */
        bool isUp(const Math::AABB& region) const;

        /**
         * @brief The digest of the fixed casters that shade a capture's box from the sun (ShadedRegion), of their Cuts.
         *
         * @param region World box the capture describes.
         * @param sun    The sun's step (shadingSun()); zero for none.
         * @return Equal for the same shade; 0 with no sun.
         */
        uint64_t shadeDigest(const Math::AABB& region, const glm::vec3& sun) const;

        /**
         * @brief Whether no asset of those casters is still coming.
         *
         * @param region World box the capture describes.
         * @param sun    The sun's step; zero for none.
         * @return So too with no sun.
         */
        bool isShadeUp(const Math::AABB& region, const glm::vec3& sun) const;

        /**
         * @brief The box a fixed object covers as it is drawn: a replaced mesh draws its old copy until the new one is up.
         *
         * @param o Its index in the RenderObjects last followed.
         * @return World box around its own and its copy's.
         */
        const Math::AABB& boxOf(uint32_t o) const { return m_objects[o].box; }

        /// How many times every object was gone over; for tests.
        uint64_t passes() const { return m_passes; }

    private:
        static constexpr uint32_t NONE = UINT32_MAX;  ///< No place in m_drawn.

        /// A mesh and a material that fixed meshes are drawn with; empty where no object is.
        struct Drawn {
            MeshHandle     mesh;
            MaterialHandle material;

            std::vector<uint32_t>     objects;  ///< Drawn with it, in no order.
            std::optional<Math::AABB> shape;    ///< The bounds of the mesh's copy; none with no copy up.

            uint64_t looks  = 0;      ///< Its share of a digest that reads Looks.
            uint64_t cuts   = 0;      ///< Its share of a digest that reads Cuts.
            bool     coming = false;
        };

        /// What stands at an index of RenderObjects.
        struct Object {
            uint64_t   looks = 0;     ///< Its share of a digest that reads Looks.
            uint64_t   cuts  = 0;     ///< Its share of a digest that reads Cuts.
            Math::AABB box;           ///< See boxOf().
            uint32_t   drawn = NONE;  ///< Its place in m_drawn; NONE for no fixed mesh.
            uint32_t   at    = 0;     ///< Its place in Drawn::objects.
            bool       casts = false;
        };

        /// How many of a part's objects are drawn with one of m_drawn.
        struct Use {
            uint32_t drawn = 0;  ///< Its place there.
            uint32_t count = 0;
        };

        /// The objects in a region, or those that shade it from a sun.
        struct Part {
            Math::AABB       region;
            glm::vec3        sun{0.0f};      ///< Zero for what is in the region.
            ShadedRegion     shaded;         ///< Unread with no sun.
            uint64_t         looks = 0;      ///< The sum of its objects' looks.
            uint64_t         cuts  = 0;      ///< The sum of their cuts.
            std::vector<Use> uses;           ///< In the order of m_drawn.
            bool             asked = false;  ///< Since the last follow().
        };

    private:
        /**
         * @brief Lists again the objects that are not as they were.
         *
         * @param objects The frame's objects.
         * @param mirror  The copies of their meshes and materials.
         * @param named   Whether the frame follows on from the last, so only RenderObjects::remade is looked at; otherwise every object is.
         */
        void listChanged(const RenderObjects& objects, const GLAssetMirror& mirror, bool named);

        /// Adds object @p o, not yet listed, to the sums and to each part it is in.
        void add(const RenderObjects& objects, uint32_t o, bool casts, const GLAssetMirror& mirror);

        /// Takes object @p o out of them; nothing for one not listed.
        void remove(uint32_t o);

        /// The place in m_drawn of @p mesh and @p material, made for a new pair.
        uint32_t drawnWith(
            const MeshHandle& mesh,
            const MaterialHandle& material,
            const GLAssetMirror& mirror
        );

        /// Looks at each pair's copies, and boxes again the objects whose mesh copy has other bounds.
        void look(const RenderObjects& objects, const GLAssetMirror& mirror);

        /// Looks at one pair's copies.
        static void lookAt(Drawn& drawn, const GLAssetMirror& mirror);

        /**
         * @brief Whether @p object is in @p part.
         *
         * By these two alone, so that remove() finds the parts add() found.
         */
        static bool isIn(const Part& part, const Object& object);

        /// Adds @p object to @p part.
        static void addTo(Part& part, const Object& object);

        /// Takes @p object, which is in @p part, out of it.
        static void removeFrom(Part& part, const Object& object);

        /// The part of @p region, or, with a @p sun, of what shades it; found now where none is kept.
        const Part& partOf(const Math::AABB& region, const glm::vec3& sun = glm::vec3(0.0f)) const;

        /// Whether no asset of @p part is still coming.
        bool isPartUp(const Part& part) const;

        /// The digest of @p part for a reader of @p reads.
        uint64_t digestOf(const Part& part, Reads reads) const;

    private:
        std::vector<Object>       m_objects;    ///< By index in RenderObjects.
        uint64_t                  m_looks = 0;  ///< The sum of their looks.
        uint64_t                  m_cuts  = 0;  ///< The sum of their cuts.
        std::vector<Drawn>        m_drawn;
        std::vector<uint32_t>     m_freeDrawn;  ///< The empty places of m_drawn.
        mutable std::vector<Part> m_parts;      ///< Those asked about in the last frame and since.

        std::map<std::pair<uint64_t, uint64_t>, uint32_t> m_drawnOf;           ///< A pair's place, by the words of its handles.
        uint32_t                                          m_lastDrawn = NONE;  ///< The place drawnWith() gave last.

        mutable uint64_t m_passes = 0;
        uint64_t m_serial         = 0;           ///< RenderObjects::serial of the frame last followed.
        uint64_t m_fixedSerial    = UINT64_MAX;  ///< RenderObjects::fixedSerial of it.
        uint64_t m_looksRevision  = 0;           ///< GLAssetMirror::looksRevision of the copies looked at.
        bool     m_coming         = false;       ///< Whether any copy was still coming then.
};

} // namespace Vkm::Engine
