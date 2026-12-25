#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "debug/draw/debug_palette.h"
#include "debug/draw/debug_category.h"
#include "ecs/entity.h"
#include "debug/draw/debug_line.h"

namespace Vkm::Engine {

/**
 * @brief How a debug drawing looks.
 *
 * A color converts to one, and the other settings chain: `DebugStyle(color).wide(3.0f).lasting(2.0f)`.
 */
struct DebugStyle {
    glm::vec4     color    = glm::vec4(0.0f);  ///< Display RGBA. With an alpha of 0, the color of the category
    float         width    = 1.5f;             ///< In points: pixels at a display density of 1
    float         seconds  = 0.0f;             ///< How long the drawing stays, in seconds of game time. 0 is one frame, or until the next tick in a fixed update
    DebugDepth    depth    = DebugDepth::Ghosted;
    DebugCategory category = DebugCategory::General;

    // Implicit, so that a color or a category alone can be passed as a style.
    DebugStyle() = default;
    DebugStyle(const glm::vec4& rgba) : color(rgba) {}
    DebugStyle(const glm::vec3& rgb) : color(rgb, 1.0f) {}
    DebugStyle(DebugPalette::Color c) : color(c.value()) {}
    DebugStyle(DebugCategory kind) : category(kind) {}

    DebugStyle& in(DebugCategory kind) {
        category = kind;
        return *this;
    }
    DebugStyle& wide(float points) {
        width = points;
        return *this;
    }
    DebugStyle& lasting(float s) {
        seconds = s;
        return *this;
    }
    DebugStyle& onTop() {
        depth = DebugDepth::OnTop;
        return *this;
    }
};

/**
 * @brief The entities that DebugViewSystem draws in the highlight color: the selection of the editor.
 */
struct DebugFocus {
    std::vector<EntityId> entities;  ///< Sorted by DebugDraw::setFocus
    EntityId              primary{};

    bool detailForFocusOnly = false;  ///< Whether details, such as the reach of a light, are drawn only for the focus

    bool has(EntityId id) const { return indexOf(id).has_value(); }

    /// Where @p id is in `entities`, none for an entity outside the focus.
    std::optional<size_t> indexOf(EntityId id) const;
};

/**
 * @brief Draws lines and simple shapes in the world, for debugging.
 *
 * A drawing stays for its frame, for DebugStyle::seconds of game time, or until the next tick when a fixed update made it.
 *
 * Any thread may draw that is done before RenderSystem collects, such as one of parallelFor. A background task (addTask) must not draw.
 */
class DebugDraw {
    public:
        static constexpr uint32_t MAX_LINES = 1u << 16;  ///< The most segments that a frame shows. Above it the shapes of the engine are dropped first, then the timed segments, then those of the tick, then those of the frame.

        static constexpr int CIRCLE_SEGMENTS = 32;  ///< For a full circle.

        static constexpr float POINT_WIDTHS = 4.0f;  ///< The diameter of a point, as a multiple of the width in its style.

        DebugDraw();
        ~DebugDraw();

        DebugDraw(const DebugDraw& other) = delete;
        DebugDraw& operator=(const DebugDraw& other) = delete;

        DebugDraw(DebugDraw && other) = delete;
        DebugDraw& operator=(DebugDraw && other) = delete;

    public:
        void line(const glm::vec3& a, const glm::vec3& b, const DebugStyle& style = {});

        /**
         * @brief Draw lines from each point to the next.
         *
         * With @p closed, the last point is connected to the first.
         */
        void polyline(
            const glm::vec3* points,
            size_t count,
            const DebugStyle& style = {},
            bool closed = false
        );
        void polyline(
            const std::vector<glm::vec3>& points,
            const DebugStyle& style = {},
            bool closed = false
        ) {
            polyline(points.data(), points.size(), style, closed);
        }

        /**
         * @brief Draw a shape of separate segments around @p center, turned by @p rotation.
         *
         * @param ends Two for each segment, in the frame of the shape.
         */
        void segments(
            const glm::vec3& center,
            const glm::quat& rotation,
            const std::vector<glm::vec3>& ends,
            const DebugStyle& style = {}
        );

        /// Draw a round dot, POINT_WIDTHS times as wide as @p style says.
        void point(const glm::vec3& at, const DebugStyle& style = {});

        /// Draw an arrow from @p from to @p to.
        void arrow(const glm::vec3& from, const glm::vec3& to, const DebugStyle& style = {});

        /// Draw a circle around @p center, at a right angle to @p normal.
        void circle(
            const glm::vec3& center,
            const glm::vec3& normal,
            float radius,
            const DebugStyle& style = {}
        );

        /**
         * @brief Draw the curve center + radius * (cos t * axisA + sin t * axisB) for a full turn.
         *
         * It is an ellipse when the axes have different lengths.
         */
        void circle(
            const glm::vec3& center,
            const glm::vec3& axisA,
            const glm::vec3& axisB,
            float radius,
            const DebugStyle& style = {}
        );

        /// Draw a part of that curve, from the angle @p from to the angle @p to, in radians.
        void arc(
            const glm::vec3& center,
            const glm::vec3& axisA,
            const glm::vec3& axisB,
            float radius,
            float from,
            float to,
            const DebugStyle& style = {}
        );

        /// Draw a sphere as three circles.
        void sphere(const glm::vec3& center, float radius, const DebugStyle& style = {});

        /// Draw a box around @p center, turned by @p rotation.
        void box(
            const glm::vec3& center,
            const glm::vec3& halfExtents,
            const glm::quat& rotation,
            const DebugStyle& style = {}
        );
        void box(const glm::vec3& center, const glm::vec3& halfExtents, const DebugStyle& style = {}) {
            box(center, halfExtents, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), style);
        }
        /**
         * @brief Draw a box in a color.
         *
         * Without these two, glm would take an RGB color for a rotation, and an RGBA color for an RGB one.
         */
        void box(const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec3& color) {
            box(center, halfExtents, DebugStyle(color));
        }
        void box(const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec4& color) {
            box(center, halfExtents, DebugStyle(color));
        }

        /// Draw the box from @p min to @p max, along the world axes.
        void bounds(const glm::vec3& min, const glm::vec3& max, const DebugStyle& style = {}) {
            box((min + max) * 0.5f, (max - min) * 0.5f, style);
        }

        /// Draw a capsule around @p center, along the +Y axis of @p rotation.
        void capsule(
            const glm::vec3& center,
            const glm::quat& rotation,
            float radius,
            float halfHeight,
            const DebugStyle& style = {}
        );

        /**
         * @brief Draw a cone from @p apex along @p axis, which is as long as the cone.
         *
         * @p halfAngle is in radians.
         */
        void cone(
            const glm::vec3& apex,
            const glm::vec3& axis,
            float halfAngle,
            const DebugStyle& style = {}
        );

        /// Draw the three axes of @p frame, each @p length long, in the colors of DebugPalette::AXES.
        void axes(const glm::mat4& frame, float length, const DebugStyle& style = {});

        // The host decides which categories are shown.
        void setShown(DebugCategory category, bool shown);
        bool shown(DebugCategory category) const;

        /// Set the entities that DebugViewSystem highlights.
        void setFocus(DebugFocus focus);
        const DebugFocus& focus() const { return m_focus; }

        /// Set a factor for all widths, on top of the density of the display.
        void setPointScale(float scale) { m_pointScale = scale; }
        float pointScale() const { return m_pointScale; }

        /**
         * @brief A fixed update begins.
         *
         * What is drawn before endTick() stays until the next tick has drawn.
         */
        void beginTick();
        void endTick() { m_inTick.store(false, std::memory_order_relaxed); }

        /**
         * @brief While this is set, nothing is drawn.
         *
         * A tick that is replayed has already been drawn.
         */
        void setMuted(bool muted) { m_muted.store(muted, std::memory_order_relaxed); }

        /**
         * @brief Merge the drawings of all threads into lines(): first the timed ones, then those of the last tick, then those of this frame.
         *
         * @param simSeconds Game time since the last frame.
         * @param worldEpoch Scene::epoch(). A change drops the timed lines and those of ticks.
         */
        void collect(float simSeconds, uint64_t worldEpoch);

        /**
         * @brief End the frame.
         *
         * When nothing collected in it, its lines are dropped.
         */
        void endFrame();

        /// The segments to draw in this frame, after collect().
        const std::vector<DebugLine>& lines() const { return m_lines; }

        /// How many segments MAX_LINES has dropped since this object was made.
        uint64_t dropped() const { return m_dropped; }

        /// A DebugDraw that draws nothing, for a host that shows no drawings and for a shipped game.
        static DebugDraw& inert();

    private:
        enum class Lifetime : uint8_t { Frame, Tick, Timed };

        struct Inert {};

        struct Pending {
            DebugLine     line;
            float         seconds  = 0.0f;  ///< For Timed: the seconds that are left
            uint32_t      tick     = 0;     ///< For Tick: the tick that it was drawn in
            Lifetime      lifetime = Lifetime::Frame;
            DebugCategory category = DebugCategory::General;
        };

        struct Buffer {
            std::vector<Pending>   pending;
            std::vector<DebugLine> shapes;       ///< The frame's lines of every category but General: what the engine draws of the scene
            uint64_t               dropped = 0;
            uint32_t               tick    = 0;  ///< The tick in which this thread last drew lines of the kind Tick
            std::thread::id        thread;
        };

    private:
        /// Make the one of inert().
        explicit DebugDraw(Inert);

        /// The buffer of the calling thread.
        Buffer& local();

        bool drawing(const DebugStyle& style) const;

        /// A segment with the look of @p style, without its ends.
        DebugLine prototype(const DebugStyle& style) const;

        /// Queue @p count finished segments in the buffer of this thread.
        void submit(const DebugLine* lines, size_t count, const DebugStyle& style);
        void submit(const std::vector<DebugLine>& lines, const DebugStyle& style) {
            submit(lines.data(), lines.size(), style);
        }

        /**
         * @brief The first step of collect(): drop the lines whose time is over, whose tick has passed or whose world is gone.
         *
         * @return Whether the world was replaced since the last collect().
         */
        bool ageStanding(float simSeconds, uint64_t worldEpoch, uint32_t tick);

        /**
         * @brief Move the timed lines and those of this tick from the buffers to their lists.
         *
         * The caller holds m_buffersMutex.
         *
         * @return The number of lines that belong to this frame only.
         */
        size_t fileBuffered(bool replaced, uint32_t tick);

        /**
         * @brief Drop the oldest lines from the lists: first the timed ones, then those of the tick.
         *
         * @return How many are left to drop, from the lines of the frame.
         */
        size_t dropStanding(size_t excess);

        /**
         * @brief Copy the lines that are shown into m_lines, then the engine's shapes that still have room, and empty the buffers.
         *
         * The caller holds m_buffersMutex.
         *
         * @return The number of shapes without room, and of lines that the buffers had already dropped.
         */
        uint64_t gatherShown(size_t frameLines, size_t frameExcess);

    private:
        const uint64_t m_id;  ///< Tells whether the buffer that a thread has cached belongs to this object. Never used twice
        bool           m_inert = false;

        std::mutex                           m_buffersMutex;
        std::vector<std::unique_ptr<Buffer>> m_buffers;

        std::atomic<uint32_t> m_shown;
        std::atomic<bool>     m_inTick{false};
        std::atomic<bool>     m_muted{false};
        std::atomic<uint32_t> m_tick{0};

        uint32_t               m_collectedTick = 0;
        uint64_t               m_epoch         = 0;
        std::vector<Pending>   m_timed;      ///< Oldest first
        std::vector<Pending>   m_tickLines;  ///< The lines of the last tick, which stay until the next one
        std::vector<DebugLine> m_lines;
        bool                   m_collected     = false;
        bool                   m_warned        = false;
        uint64_t               m_dropped       = 0;

        DebugFocus m_focus;
        float      m_pointScale = 1.0f;
};

} // namespace Vkm::Engine
