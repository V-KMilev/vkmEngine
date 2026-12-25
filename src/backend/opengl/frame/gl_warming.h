#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Vkm::Engine {

struct RenderObjects;

/**
 * @brief Draws behind the loading screen, in slices, each material and mesh of a world that no slice has drawn, so a frame of play pays no first touch of them.
 */
class GLWarming {
    public:
        GLWarming()  = default;
        ~GLWarming() = default;

        GLWarming(const GLWarming& other) = delete;
        GLWarming& operator=(const GLWarming& other) = delete;

        GLWarming(GLWarming && other) = delete;
        GLWarming& operator=(GLWarming && other) = delete;

    public:
        /// Owe every material and mesh of @p objects that no slice has drawn, and list an object for each.
        void begin(const RenderObjects& objects);

        /**
         * @brief Take the frame's objects, before its slices.
         *
         * Lists what is still owed again when an object changed more than where it stands (RenderObjects::remade), or the objects are fewer.
         */
        void follow(const RenderObjects& objects);

        /**
         * @brief The next slice to draw: the next @p count objects listed, or as many as are left.
         *
         * @param objects The frame's objects, which begin() or follow() had this frame.
         * @param count   How many, one at the least.
         * @return The slice, as indices into @p objects, valid until the next call.
         */
        const std::vector<uint32_t>& slice(const RenderObjects& objects, size_t count);

        /// Forget the world warmed: the next one is drawn anew.
        void forget();

        /// The objects left to draw.
        uint32_t left() const { return static_cast<uint32_t>(m_listed.size() - m_next); }

        /// The objects drawn since the world came, for tests.
        uint32_t done() const { return m_done; }

    private:
        /// Materials and meshes, each by its id.
        struct Ids {
            std::vector<bool> materials;
            std::vector<bool> meshes;
        };

    private:
        /// List an object of @p objects for each thing owed: in scene order, then what only the eye sees.
        void list(const RenderObjects& objects);

    private:
        Ids                   m_drawn;       ///< What the world's slices drew.
        Ids                   m_owed;        ///< What begin() found and no slice has drawn since.
        Ids                   m_rest;        ///< Scratch of list(): what is owed and not listed yet.
        std::vector<uint32_t> m_listed;      ///< The objects listed last.
        size_t                m_next   = 0;  ///< The first of them not drawn.
        std::vector<uint32_t> m_slice;
        uint32_t              m_done   = 0;
        uint64_t              m_serial = 0;  ///< RenderObjects::serial the list is of.
        size_t                m_count  = 0;  ///< How many objects that frame had.
};

} // namespace Vkm::Engine
