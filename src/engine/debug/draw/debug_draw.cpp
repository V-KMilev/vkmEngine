#define VKM_LOG_CATEGORY "DEBUG_DRAW"

#include "debug/draw/debug_draw.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/packing.hpp>

#include "vkm_log/logger.h"

#include "base/math/axes.h"
#include "base/math/rotation.h"

namespace Vkm::Engine {

namespace {

std::atomic<uint64_t> g_nextId{1};  ///< The source of DebugDraw::m_id.

struct LocalBuffer {
    uint64_t owner  = 0;
    void*    buffer = nullptr;
};
thread_local LocalBuffer t_local;

thread_local std::vector<DebugLine> t_scratch;  ///< The segments of the shape that is being drawn.

constexpr size_t QUEUE_SLACK = DebugDraw::MAX_LINES / 4;  ///< How many segments past MAX_LINES the queue of a thread can hold before submit() drops its oldest.

static_assert(static_cast<uint32_t>(DebugCategory::Count) <= 32, "DebugDraw's shown mask is 32 bits");

constexpr uint32_t SHOWN_AT_START = 1u << static_cast<uint32_t>(DebugCategory::General);

DebugLine between(const DebugLine& proto, const glm::vec3& a, const glm::vec3& b) {
    DebugLine line = proto;
    line.a = a;
    line.b = b;
    return line;
}

void appendArc(
    std::vector<DebugLine>& out,
    const DebugLine& proto,
    const glm::vec3& center,
    const glm::vec3& axisA,
    const glm::vec3& axisB,
    float radius,
    float from,
    float to
) {
    const float turn   = std::abs(to - from) / glm::two_pi<float>();
    const int segments = std::max(2, static_cast<int>(std::ceil(turn * DebugDraw::CIRCLE_SEGMENTS)));
    glm::vec3 last     = center + (axisA * std::cos(from) + axisB * std::sin(from)) * radius;
    for (int s = 1; s <= segments; ++s) {
        const float t = from + (to - from) * (static_cast<float>(s) / static_cast<float>(segments));
        const glm::vec3 next = center + (axisA * std::cos(t) + axisB * std::sin(t)) * radius;
        out.push_back(between(proto, last, next));
        last = next;
    }
}

void appendCapsule(
    std::vector<DebugLine>& out,
    const DebugLine& proto,
    const glm::vec3& bottom,
    const glm::vec3& top,
    const glm::vec3& u,
    const glm::vec3& v,
    float radius
) {
    const glm::vec3 axis = glm::normalize(top - bottom);
    appendArc(out, proto, top, u, v, radius, 0.0f, glm::two_pi<float>());
    appendArc(out, proto, bottom, u, v, radius, 0.0f, glm::two_pi<float>());
    for (const glm::vec3& side : {u, -u, v, -v}) {
        out.push_back(between(proto, bottom + side * radius, top + side * radius));
    }
    appendArc(out, proto, top, u, axis, radius, 0.0f, glm::pi<float>());
    appendArc(out, proto, top, v, axis, radius, 0.0f, glm::pi<float>());
    appendArc(out, proto, bottom, u, -axis, radius, 0.0f, glm::pi<float>());
    appendArc(out, proto, bottom, v, -axis, radius, 0.0f, glm::pi<float>());
}

// In the index of a corner, bit 2 is x, bit 1 is y and bit 0 is z.
void appendCorners(std::vector<DebugLine>& out, const DebugLine& proto, const glm::vec3 (&corners)[8]) {
    // An edge connects two corners whose indices differ in one bit.
    static constexpr int EDGES[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7},
        {0, 2}, {1, 3}, {4, 6}, {5, 7},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& edge : EDGES) out.push_back(between(proto, corners[edge[0]], corners[edge[1]]));
}

// The format of DebugLine::color.
uint32_t pack(const glm::vec4& color) {
    return glm::packUnorm4x8(glm::clamp(color, 0.0f, 1.0f));
}

uint32_t pack(const DebugPalette::Color& color) {
    return color.r | color.g << 8 | color.b << 16 | static_cast<uint32_t>(color.a) << 24;
}

bool entityBefore(EntityId a, EntityId b) {
    return a.slot() != b.slot() ? a.slot() < b.slot() : a.generation() < b.generation();
}

} // namespace

std::optional<size_t> DebugFocus::indexOf(EntityId id) const {
    const auto found = std::lower_bound(entities.begin(), entities.end(), id, entityBefore);
    if (found == entities.end() || *found != id) return std::nullopt;
    return static_cast<size_t>(found - entities.begin());
}

DebugDraw::DebugDraw()
    : m_id(g_nextId.fetch_add(1, std::memory_order_relaxed))
    , m_shown(SHOWN_AT_START) {}

DebugDraw::~DebugDraw() = default;

DebugDraw::DebugDraw(Inert)
    : DebugDraw() {
    m_inert = true;
}

DebugDraw& DebugDraw::inert() {
    static DebugDraw s_none(Inert{});
    return s_none;
}

DebugDraw::Buffer& DebugDraw::local() {
    if (t_local.owner == m_id) return *static_cast<Buffer*>(t_local.buffer);

    const std::thread::id self = std::this_thread::get_id();
    const std::lock_guard<std::mutex> lock(m_buffersMutex);
    Buffer* found = nullptr;
    for (const std::unique_ptr<Buffer>& buffer : m_buffers) {
        if (buffer->thread == self) found = buffer.get();
    }
    if (!found) {
        m_buffers.push_back(std::make_unique<Buffer>());
        found         = m_buffers.back().get();
        found->thread = self;
    }
    t_local = {m_id, found};
    return *found;
}

bool DebugDraw::drawing(const DebugStyle& style) const {
    if (m_inert || m_muted.load(std::memory_order_relaxed)) return false;
    return (m_shown.load(std::memory_order_relaxed) >> static_cast<uint32_t>(style.category)) & 1u;
}

DebugLine DebugDraw::prototype(const DebugStyle& style) const {
    DebugLine line;
    line.color = style.color.w > 0.0f ? pack(style.color) : pack(DebugPalette::of(style.category));
    line.width = style.width;
    line.flags = static_cast<uint32_t>(style.depth);
    return line;
}

void DebugDraw::submit(const DebugLine* lines, size_t count, const DebugStyle& style) {
    if (count == 0) return;
    const Lifetime lifetime = style.seconds > 0.0f ? Lifetime::Timed
        : m_inTick.load(std::memory_order_relaxed) ? Lifetime::Tick
        : Lifetime::Frame;
    const uint32_t tick = m_tick.load(std::memory_order_relaxed);

    Buffer& buffer = local();
    if (lifetime == Lifetime::Frame && style.category != DebugCategory::General) {
        const size_t taken = std::min(count, MAX_LINES - buffer.shapes.size());
        buffer.shapes.insert(buffer.shapes.end(), lines, lines + taken);
        buffer.dropped += count - taken;
        return;
    }

    std::vector<Pending>& pending = buffer.pending;
    // Lines of an earlier tick would never be shown.
    if (lifetime == Lifetime::Tick && buffer.tick != tick) {
        const auto stale = [tick](const Pending& p) {
            return p.lifetime == Lifetime::Tick && p.tick != tick;
        };
        pending.erase(std::remove_if(pending.begin(), pending.end(), stale), pending.end());
        buffer.tick = tick;
    }
    for (size_t i = 0; i < count; ++i) {
        pending.push_back({lines[i], style.seconds, tick, lifetime, style.category});
    }

    // Also limited here, for a loop that never reaches collect().
    if (pending.size() > MAX_LINES + QUEUE_SLACK) {
        const size_t excess = pending.size() - MAX_LINES;
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(excess));
        buffer.dropped += excess;
    }
}

void DebugDraw::line(const glm::vec3& a, const glm::vec3& b, const DebugStyle& style) {
    if (!drawing(style)) return;
    const DebugLine one = between(prototype(style), a, b);
    submit(&one, 1, style);
}

void DebugDraw::polyline(const glm::vec3* points, size_t count, const DebugStyle& style, bool closed) {
    if (!drawing(style) || count < 2) return;
    const DebugLine proto = prototype(style);
    t_scratch.clear();
    for (size_t i = 0; i + 1 < count; ++i) t_scratch.push_back(between(proto, points[i], points[i + 1]));
    if (closed && count > 2) t_scratch.push_back(between(proto, points[count - 1], points[0]));
    submit(t_scratch, style);
}

void DebugDraw::segments(
    const glm::vec3& center,
    const glm::quat& rotation,
    const std::vector<glm::vec3>& ends,
    const DebugStyle& style
) {
    if (!drawing(style)) return;
    const DebugLine proto = prototype(style);
    const glm::mat3 turn  = glm::mat3_cast(rotation);
    t_scratch.clear();
    for (size_t i = 0; i + 1 < ends.size(); i += 2) {
        t_scratch.push_back(between(proto, center + turn * ends[i], center + turn * ends[i + 1]));
    }
    submit(t_scratch, style);
}

void DebugDraw::point(const glm::vec3& at, const DebugStyle& style) {
    if (!drawing(style)) return;
    DebugLine dot = between(prototype(style), at, at);
    dot.width *= POINT_WIDTHS;
    submit(&dot, 1, style);
}

void DebugDraw::arrow(const glm::vec3& from, const glm::vec3& to, const DebugStyle& style) {
    if (!drawing(style)) return;
    const DebugLine proto = prototype(style);
    t_scratch.clear();
    t_scratch.push_back(between(proto, from, to));

    const glm::vec3 shaft = to - from;
    if (Math::hasDirection(shaft)) {
        const float length  = glm::length(shaft);
        const glm::vec3 dir = shaft / length;
        const float head    = length * 0.2f;
        glm::vec3 across, up;
        Math::orthoBasis(dir, across, up);
        const glm::vec3 base = to - dir * head;
        for (const glm::vec3& side : {across, -across, up, -up}) {
            t_scratch.push_back(between(proto, to, base + side * (head * 0.4f)));
        }
    }
    submit(t_scratch, style);
}

void DebugDraw::circle(
    const glm::vec3& center,
    const glm::vec3& normal,
    float radius,
    const DebugStyle& style
) {
    if (!drawing(style) || !Math::hasDirection(normal)) return;
    glm::vec3 axisA, axisB;
    Math::orthoBasis(glm::normalize(normal), axisA, axisB);
    circle(center, axisA, axisB, radius, style);
}

void DebugDraw::circle(
    const glm::vec3& center,
    const glm::vec3& axisA,
    const glm::vec3& axisB,
    float radius,
    const DebugStyle& style
) {
    arc(center, axisA, axisB, radius, 0.0f, glm::two_pi<float>(), style);
}

void DebugDraw::arc(
    const glm::vec3& center,
    const glm::vec3& axisA,
    const glm::vec3& axisB,
    float radius,
    float from,
    float to,
    const DebugStyle& style
) {
    if (!drawing(style)) return;
    t_scratch.clear();
    appendArc(t_scratch, prototype(style), center, axisA, axisB, radius, from, to);
    submit(t_scratch, style);
}

void DebugDraw::sphere(const glm::vec3& center, float radius, const DebugStyle& style) {
    if (!drawing(style)) return;
    const DebugLine proto = prototype(style);
    const float turn = glm::two_pi<float>();
    t_scratch.clear();
    appendArc(t_scratch, proto, center, Math::WORLD_RIGHT, Math::WORLD_UP, radius, 0.0f, turn);
    appendArc(t_scratch, proto, center, Math::WORLD_RIGHT, -Math::WORLD_FORWARD, radius, 0.0f, turn);
    appendArc(t_scratch, proto, center, Math::WORLD_UP, -Math::WORLD_FORWARD, radius, 0.0f, turn);
    submit(t_scratch, style);
}

void DebugDraw::box(
    const glm::vec3& center,
    const glm::vec3& halfExtents,
    const glm::quat& rotation,
    const DebugStyle& style
) {
    if (!drawing(style)) return;
    const glm::mat3 turn = glm::mat3_cast(rotation);
    glm::vec3 corners[8];
    for (int k = 0; k < 8; ++k) {
        const glm::vec3 sign((k & 4) ? 1.0f : -1.0f, (k & 2) ? 1.0f : -1.0f, (k & 1) ? 1.0f : -1.0f);
        corners[k] = center + turn * (halfExtents * sign);
    }
    t_scratch.clear();
    appendCorners(t_scratch, prototype(style), corners);
    submit(t_scratch, style);
}

void DebugDraw::capsule(
    const glm::vec3& center,
    const glm::quat& rotation,
    float radius,
    float halfHeight,
    const DebugStyle& style
) {
    if (!drawing(style)) return;
    const glm::mat3 turn = glm::mat3_cast(rotation);
    if (halfHeight <= 0.0f) {
        sphere(center, radius, style);
        return;
    }
    t_scratch.clear();
    appendCapsule(
        t_scratch,
        prototype(style),
        center - turn[1] * halfHeight,
        center + turn[1] * halfHeight,
        turn[0],
        turn[2],
        radius
    );
    submit(t_scratch, style);
}

void DebugDraw::cone(const glm::vec3& apex, const glm::vec3& axis, float halfAngle, const DebugStyle& style) {
    if (!drawing(style) || !Math::hasDirection(axis)) return;
    const float     length = glm::length(axis);
    const glm::vec3 dir    = axis / length;
    glm::vec3 u, v;
    Math::orthoBasis(dir, u, v);
    // At 90 degrees the cone has no base.
    const float     radius = length * std::tan(std::min(std::abs(halfAngle), glm::radians(89.0f)));
    const glm::vec3 base   = apex + axis;
    const DebugLine proto  = prototype(style);
    t_scratch.clear();
    appendArc(t_scratch, proto, base, u, v, radius, 0.0f, glm::two_pi<float>());
    for (const glm::vec3& side : {u, -u, v, -v}) {
        t_scratch.push_back(between(proto, apex, base + side * radius));
    }
    submit(t_scratch, style);
}

void DebugDraw::axes(const glm::mat4& frame, float length, const DebugStyle& style) {
    if (!drawing(style)) return;
    const glm::vec3 origin(frame[3]);
    DebugLine proto = prototype(style);
    t_scratch.clear();
    for (int axis = 0; axis < 3; ++axis) {
        const glm::vec3 dir(frame[axis]);
        if (!Math::hasDirection(dir)) continue;
        const float size = glm::length(dir);
        proto.color = pack(DebugPalette::AXES[axis]);
        t_scratch.push_back(between(proto, origin, origin + dir * (length / size)));
    }
    submit(t_scratch, style);
}

void DebugDraw::setShown(DebugCategory category, bool shown) {
    const uint32_t bit = 1u << static_cast<uint32_t>(category);
    if (shown) m_shown.fetch_or(bit, std::memory_order_relaxed);
    else       m_shown.fetch_and(~bit, std::memory_order_relaxed);
}

bool DebugDraw::shown(DebugCategory category) const {
    return (m_shown.load(std::memory_order_relaxed) >> static_cast<uint32_t>(category)) & 1u;
}

void DebugDraw::setFocus(DebugFocus focus) {
    std::sort(focus.entities.begin(), focus.entities.end(), entityBefore);
    m_focus = std::move(focus);
}

void DebugDraw::beginTick() {
    m_tick.fetch_add(1, std::memory_order_relaxed);
    m_inTick.store(true, std::memory_order_relaxed);
}

void DebugDraw::collect(float simSeconds, uint64_t worldEpoch) {
    m_collected = true;
    const uint32_t tick     = m_tick.load(std::memory_order_relaxed);
    const bool     replaced = ageStanding(simSeconds, worldEpoch, tick);

    uint64_t dropped = 0;
    {
        const std::lock_guard<std::mutex> buffers(m_buffersMutex);
        const size_t frameLines = fileBuffered(replaced, tick);

        const size_t total  = m_timed.size() + m_tickLines.size() + frameLines;
        const size_t excess = total > MAX_LINES ? total - MAX_LINES : 0;
        dropped = excess + gatherShown(frameLines, dropStanding(excess));
    }

    if (dropped == 0) return;
    m_dropped += dropped;
    if (!m_warned) {
        m_warned = true;
        LOG_WARNING("More than %u debug lines in a frame, so not all are drawn", MAX_LINES);
    }
}

bool DebugDraw::ageStanding(float simSeconds, uint64_t worldEpoch, uint32_t tick) {
    // Also those that this frame drew before the world was replaced.
    const bool replaced = worldEpoch != m_epoch;
    if (replaced) {
        m_epoch = worldEpoch;
        m_timed.clear();
        m_tickLines.clear();
    }

    // Before the new lines of this frame join them, so that each is shown for the whole of its first frame.
    for (Pending& timed : m_timed) timed.seconds -= simSeconds;
    const auto spent = [](const Pending& timed) { return timed.seconds <= 0.0f; };
    m_timed.erase(std::remove_if(m_timed.begin(), m_timed.end(), spent), m_timed.end());

    // A tick has run. Its lines replace those of the tick before, even if it drew none.
    if (tick != m_collectedTick) {
        m_tickLines.clear();
        m_collectedTick = tick;
    }
    return replaced;
}

size_t DebugDraw::fileBuffered(bool replaced, uint32_t tick) {
    // The lines of the frame are only counted here. gatherShown() copies them.
    size_t frameLines = 0;
    for (const std::unique_ptr<Buffer>& buffer : m_buffers) {
        for (const Pending& pending : buffer->pending) {
            switch (pending.lifetime) {
                case Lifetime::Timed:
                    if (!replaced) m_timed.push_back(pending);
                    break;
                case Lifetime::Tick:
                    if (!replaced && pending.tick == tick) m_tickLines.push_back(pending);
                    break;
                case Lifetime::Frame:
                    ++frameLines;
                    break;
            }
        }
    }
    return frameLines;
}

size_t DebugDraw::dropStanding(size_t excess) {
    const auto drop = [&excess](std::vector<Pending>& list) {
        const size_t n = std::min(excess, list.size());
        list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(n));
        excess -= n;
    };
    drop(m_timed);
    drop(m_tickLines);
    return excess;
}

uint64_t DebugDraw::gatherShown(size_t frameLines, size_t frameExcess) {
    // Lines of a hidden category stay, and are shown again later.
    const uint32_t shownNow = m_shown.load(std::memory_order_relaxed);
    const auto showing = [shownNow](const Pending& p) {
        return (shownNow >> static_cast<uint32_t>(p.category)) & 1u;
    };
    m_lines.clear();
    m_lines.reserve(m_timed.size() + m_tickLines.size() + frameLines - frameExcess);
    for (const Pending& timed : m_timed) {
        if (showing(timed)) m_lines.push_back(timed.line);
    }
    for (const Pending& ticked : m_tickLines) {
        if (showing(ticked)) m_lines.push_back(ticked.line);
    }

    for (const std::unique_ptr<Buffer>& buffer : m_buffers) {
        for (const Pending& pending : buffer->pending) {
            if (pending.lifetime != Lifetime::Frame) continue;
            if (frameExcess > 0) {
                --frameExcess;
                continue;
            }
            m_lines.push_back(pending.line);
        }
        buffer->pending.clear();
    }

    uint64_t dropped = 0;
    for (const std::unique_ptr<Buffer>& buffer : m_buffers) {
        const std::vector<DebugLine>& shapes = buffer->shapes;
        const size_t taken = std::min(shapes.size(), MAX_LINES - m_lines.size());
        m_lines.insert(m_lines.end(), shapes.begin(), shapes.begin() + static_cast<std::ptrdiff_t>(taken));
        dropped += shapes.size() - taken + std::exchange(buffer->dropped, 0);
        buffer->shapes.clear();
    }
    return dropped;
}

void DebugDraw::endFrame() {
    if (!m_collected) {
        // Nothing showed this frame. Timed lines and those of the last tick wait for one that is shown.
        const uint32_t tick = m_tick.load(std::memory_order_relaxed);
        const std::lock_guard<std::mutex> buffers(m_buffersMutex);
        for (const std::unique_ptr<Buffer>& buffer : m_buffers) {
            buffer->shapes.clear();
            std::vector<Pending>& pending = buffer->pending;
            pending.erase(
                std::remove_if(pending.begin(), pending.end(), [tick](const Pending& p) {
                    return p.lifetime == Lifetime::Frame || (p.lifetime == Lifetime::Tick && p.tick != tick);
                }),
                pending.end()
            );
        }
    }
    m_collected = false;
}

} // namespace Vkm::Engine
