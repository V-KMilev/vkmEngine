#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief One rig's range in the frame's pose arrays, and what the pose says of its extent.
 *
 * `first` and `count` address both `PoseBuffer::global()` and `PoseBuffer::palette()`. The bounds are the bones' only: whoever knows the mesh grows them by its skin.
 */
struct PoseSlice {
    uint32_t first = 0;
    uint32_t count = 0;

    Math::AABB origins;  ///< The posed bone origins' box, rig model space.

    float maxBoneScale = 1.0f;  ///< The largest scale any bone carries in this pose, never below 1.
};

/**
 * @brief A writable view of one slice, for whatever composes the pose.
 *
 * Valid until the buffer is resized.
 */
struct PoseWrite {
    PoseSlice* slice   = nullptr;
    glm::mat4* global  = nullptr;
    glm::mat4* palette = nullptr;
};

/**
 * @brief Every rig's pose for one frame, published on FrameProducts::poses.
 *
 * `global` is the pose in rig model space; `palette` is `global[b] * inverseBind[b]` for the vertex stage.
 */
class PoseBuffer {
    public:
        PoseBuffer() = default;
        ~PoseBuffer() = default;

        PoseBuffer(const PoseBuffer& other) = delete;
        PoseBuffer& operator=(const PoseBuffer& other) = delete;

        PoseBuffer(PoseBuffer && other) = delete;
        PoseBuffer& operator=(PoseBuffer && other) = delete;

    public:
        /**
         * @brief Drop the last frame's slices and mapping, keeping the capacity.
         */
        void clear();

        /**
         * @brief Reserve @p boneCount bones in a row for one rig.
         *
         * Invalidates every PoseWrite handed out, so add every slice before composing any.
         *
         * @param boneCount The rig's bones.
         * @return The new slice's index, for writeTo() and mapEntity().
         */
        uint32_t addSlice(uint32_t boneCount);

        /**
         * @brief Record that @p entity is driven by @p slice.
         *
         * @param entity The entity the slice poses, generation included.
         * @param slice As addSlice() returned it.
         */
        void mapEntity(EntityId entity, uint32_t slice);

        /**
         * @brief A writable view of @p slice.
         *
         * Writes nothing, so distinct slices may be filled from several threads at once.
         *
         * @param slice As addSlice() returned it.
         * @return Pointers into this buffer's arrays, valid until the next addSlice().
         */
        PoseWrite writeTo(uint32_t slice);

        /**
         * @brief The slice driving @p entity.
         *
         * It answers for the rig entity and every descendant, down to a nested Animator, which has its own slice. Keyed on the whole id, so a slot reused before the next tick never skins a new entity with another rig's matrices.
         *
         * @param entity The entity.
         * @return The slice, or nullptr when nothing poses that entity.
         */
        const PoseSlice* sliceOf(EntityId entity) const;

        const std::vector<PoseSlice>& slices()  const { return m_slices; }
        const std::vector<glm::mat4>& global()  const { return m_global; }
        const std::vector<glm::mat4>& palette() const { return m_palette; }

    private:
        /**
         * @brief Which entity a slot's slice was mapped for, and the slice.
         */
        struct Mapping {
            EntityId entity{};
            uint32_t slice = 0;
        };

    private:
        std::vector<glm::mat4> m_global;         ///< Model-space bone transforms: the pose.
        std::vector<glm::mat4> m_palette;        ///< global[b] * inverseBind[b].
        std::vector<PoseSlice> m_slices;
        std::vector<Mapping>   m_sliceOfEntity;  ///< By entity slot; a null entity where nothing is posed.
};

/**
 * @brief Write into @p out's slice the bounds the pose composed into it implies.
 *
 * Every composer ends with it, so a skinned mesh is bounded alike whichever posed it. A slice with no bones has its origins at zero.
 *
 * @param out The slice just composed; its `global` poses are final.
 */
void finishSlice(const PoseWrite& out);

} // namespace Vkm::Engine
