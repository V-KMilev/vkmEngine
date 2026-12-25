#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"

namespace Vkm::Engine {

struct RenderObjects;

/**
 * @brief How much of the frame's objects a copy kept between frames holds: which frame's they are, and how many from the first.
 *
 * An owner calls follow() once a frame, brings what it holds up to date as follow() says, then writes the missing objects and says so with markWritten().
 */
class GLHeldObjects {
    public:
        static constexpr uint32_t PIECE = static_cast<uint32_t>(PagedArray<glm::mat4>::PAGE);  ///< A page of their columns, which lies in one run of memory.

        /// What a frame's objects ask of the copy.
        enum class Follow : uint8_t {
            Still,    ///< Nothing: what it holds is as it was, or was taken this frame already.
            Changed,  ///< The held objects that RenderObjects::changed names are written again, or those that its `remade` does where a copy holds nothing of where they stand.
            Again,    ///< Every object is written again: the copy holds none now.
        };

    public:
        GLHeldObjects()  = default;
        ~GLHeldObjects() = default;

        GLHeldObjects(const GLHeldObjects& other) = default;
        GLHeldObjects& operator=(const GLHeldObjects& other) = default;

        GLHeldObjects(GLHeldObjects && other) = default;
        GLHeldObjects& operator=(GLHeldObjects && other) = default;

    public:
        /**
         * @brief Follows the frame's objects: those gone from the end are held no more, and new ones are missing until written.
         *
         * @param objects The frame's objects.
         * @param source  What else the copy is made from, as a number. A change asks for every object again.
         * @return What the owner writes again: every object for a frame that does not follow on from the last one taken (RenderObjects::followsOn).
         */
        Follow follow(const RenderObjects& objects, uint64_t source = 0);

        /**
         * @brief Says that the copy now holds every object before @p end.
         *
         * @param objects The objects follow() had this frame, which the piece was written from.
         * @param end     Past the last object written; done() plus piece() for a whole piece.
         */
        void markWritten(const RenderObjects& objects, uint32_t end);

        /// The objects of the next piece: PIECE, or as many as are missing; 0 once the copy is whole.
        uint32_t piece() const;

        /// Whether the copy holds every object of the last frame taken; false before the first.
        bool isComplete() const { return m_taken && m_done == m_total; }

        /// Whether the copy holds every one of @p objects as it is this frame.
        bool isCompleteFor(const RenderObjects& objects) const;

        /**
         * @brief Whether the copy was never begun again.
         *
         * A copy begun again is written whole, as a paced one might never end.
         */
        bool isFirstFill() const { return m_firstFill; }

        /// The objects held, from the first.
        uint32_t done() const { return m_done; }

        /// The objects of the last frame taken.
        uint32_t total() const { return m_total; }

    private:
        uint64_t m_serial    = 0;      ///< RenderObjects::serial of the last frame taken.
        uint64_t m_source    = 0;      ///< The source it was taken with.
        uint32_t m_total     = 0;      ///< See total().
        uint32_t m_done      = 0;      ///< See done().
        bool     m_taken     = false;  ///< Whether a frame was taken.
        bool     m_firstFill = true;   ///< See isFirstFill().
};

/**
 * @brief The objects a frame writes again, gathered into runs that are each sent to the GPU as one.
 *
 * Objects are added in ascending order. Those less than GAP apart share a run, with the unchanged ones between them. Past MOST runs all become one.
 */
class GLObjectRuns {
    public:
        static constexpr uint32_t GAP  = 128;  ///< Objects nearer than this share a run.
        static constexpr size_t   MOST = 64;   ///< The most runs.

        using Run = std::pair<uint32_t, uint32_t>;  ///< The first object, and past the last.

    public:
        GLObjectRuns()  = default;
        ~GLObjectRuns() = default;

        GLObjectRuns(const GLObjectRuns& other) = default;
        GLObjectRuns& operator=(const GLObjectRuns& other) = default;

        GLObjectRuns(GLObjectRuns && other) = default;
        GLObjectRuns& operator=(GLObjectRuns && other) = default;

    public:
        /// Holds no run.
        void clear() { m_runs.clear(); }

        /// Adds @p object, after every one added before it.
        void add(uint32_t object);

        std::vector<Run>::const_iterator begin() const { return m_runs.begin(); }
        std::vector<Run>::const_iterator end() const   { return m_runs.end(); }

    private:
        std::vector<Run> m_runs;  ///< Ascending, and apart.
};

} // namespace Vkm::Engine
