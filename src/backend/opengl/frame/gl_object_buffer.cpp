#include "frame/gl_object_buffer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

#include <glm/glm.hpp>

#include "vkm_log/assert.h"
#include "vkm_opengl/buffer/stream_ring.h"

#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "base/profiler.h"
#include "frame/draw/gl_draw_list.h"
#include "base/math/aabb.h"
#include "core/frame/render_objects.h"

namespace Vkm::Engine {

static_assert(
    sizeof(Math::AABB) == 6 * sizeof(float),
    "shaders/opengl/include/objects.glsl reads a box as six floats"
);
static_assert(
    sizeof(InstanceLook) == sizeof(uint32_t) + 3 * sizeof(float),
    "shaders/opengl/include/objects.glsl reads a look as a uint and three floats"
);

namespace {

template <typename T>
void patchColumn(
    Vkm::OpenGL::DeviceStream& stream,
    Vkm::OpenGL::StreamRing& ring,
    const PagedArray<T>& column,
    uint32_t first,
    uint32_t end
) {
    for (uint32_t i = first; i < end;) {
        size_t inPage = 0;
        const T* run  = column.run(i, inPage);
        const auto n  = static_cast<uint32_t>(std::min<size_t>(inPage, end - i));
        stream.patch(ring, i * static_cast<uint32_t>(sizeof(T)), run, n * static_cast<uint32_t>(sizeof(T)));
        i += n;
    }
}

constexpr std::array<uint32_t, 4> BYTES = {
    sizeof(glm::mat4),
    sizeof(InstanceLook),
    sizeof(uint32_t),
    sizeof(Math::AABB)
};  ///< Bytes an object takes in each column, in Column's order.

uint32_t swayBits(float sway) {
    const float parts = std::clamp(sway * INSTANCE_SWAY_ONE, 0.0f, static_cast<float>(INSTANCE_SWAY_MASK));
    return static_cast<uint32_t>(std::lround(parts)) << INSTANCE_SWAY_SHIFT;
}

// The most a column holds fits a 32-bit size.
uint64_t mostOf(uint8_t column) {
    return uint64_t{INSTANCE_OBJECT_MASK + 1u} * BYTES[column];
}

} // namespace

GLObjectBuffer::GLObjectBuffer()  = default;
GLObjectBuffer::~GLObjectBuffer() = default;

void GLObjectBuffer::upload(
    const RenderObjects& objects,
    bool boxed,
    Vkm::OpenGL::StreamRing& stream,
    bool paced
) {
    PROFILE_SCOPE("Objects/Upload");
    VKM_ASSERT(
        objects.models.size() <= INSTANCE_OBJECT_MASK + 1u,
        "An instance names an object in INSTANCE_OBJECT_BITS"
    );

    m_boxed = boxed;

    // The boxes hold nothing from a frame that did not carry them, so as they come or go every object is written again.
    const GLHeldObjects::Follow follow = m_held.follow(objects, boxed ? 1u : 0u);
    if (follow != GLHeldObjects::Follow::Still) {
        m_runs.clear();
        for (const uint32_t object : objects.changed) {
            if (object >= m_held.done()) break;
            m_runs.add(object);
        }
        for (uint8_t c = 0; c < COLUMNS; ++c) {
            const auto column = static_cast<Column>(c);
            if (!carries(column)) continue;
            Vkm::OpenGL::DeviceStream& copy = m_copies[c].stream;
            // Emptied first, so a buffer made larger copies none of the old.
            if (follow == GLHeldObjects::Follow::Again) copy.resize(stream, 0);
            copy.resize(stream, bytesOf(column));
            for (const auto& [first, end] : m_runs) write(column, objects, stream, first, end);
        }
    }
    if (paced && m_held.isFirstFill()) return;
    while (fill(objects, stream) > 0) {}
}

uint32_t GLObjectBuffer::fill(const RenderObjects& objects, Vkm::OpenGL::StreamRing& stream) {
    const uint32_t piece = m_held.piece();
    if (piece == 0) return 0;
    const uint32_t first = m_held.done();
    for (uint8_t c = 0; c < COLUMNS; ++c) {
        const auto column = static_cast<Column>(c);
        if (carries(column)) write(column, objects, stream, first, first + piece);
    }
    m_held.markWritten(objects, first + piece);
    return piece;
}

uint64_t GLObjectBuffer::mostBytes(size_t objects) {
    // Each column is written a page at a time.
    const uint64_t pages = (objects + GLHeldObjects::PIECE - 1) / GLHeldObjects::PIECE;
    const uint64_t bytes = objects * std::accumulate(BYTES.begin(), BYTES.end(), uint64_t{0});
    return Vkm::OpenGL::StreamRing::roomFor(bytes, static_cast<uint32_t>(COLUMNS * pages));
}

bool GLObjectBuffer::outgrowing() const {
    for (uint8_t c = 0; c < COLUMNS; ++c) {
        if (outgrows(static_cast<Column>(c))) return true;
    }
    return false;
}

void GLObjectBuffer::grow(Vkm::OpenGL::StreamRing& stream) {
    for (uint8_t c = 0; c < COLUMNS; ++c) {
        const auto column = static_cast<Column>(c);
        if (!outgrows(column)) continue;
        Copy& copy = m_copies[c];
        const uint32_t bytes = bytesOf(column);
        const auto room = static_cast<uint64_t>(std::ceil(bytes / FILL_MARK));
        copy.stream.reserve(stream, static_cast<uint32_t>(std::min(room, mostOf(column))));
        copy.grownFor = bytes;
        return;
    }
}

bool GLObjectBuffer::carries(Column column) const {
    return column != BOXES || m_boxed;
}

void GLObjectBuffer::write(
    Column column,
    const RenderObjects& objects,
    Vkm::OpenGL::StreamRing& stream,
    uint32_t first,
    uint32_t end
) {
    Vkm::OpenGL::DeviceStream& copy = m_copies[column].stream;
    switch (column) {
        case MODELS:
            patchColumn(copy, stream, objects.models, first, end);
            break;
        case LOOKS: {
            m_lookScratch.clear();
            for (uint32_t i = first; i < end; ++i) {
                const ObjectDraw& draw = objects.draws[i];
                uint32_t flags = swayBits(draw.sway) | static_cast<uint32_t>(draw.water) << INSTANCE_WATER_SHIFT;
                if (draw.viewmodel)      flags |= INSTANCE_FLAG_VIEWMODEL;
                if (draw.fixed)          flags |= INSTANCE_FLAG_FIXED;
                if (objects.isGround(i)) flags |= INSTANCE_FLAG_GROUND;
                m_lookScratch.push_back({flags, draw.color});
            }
            copy.patch(stream, first * BYTES[LOOKS], m_lookScratch.data(), (end - first) * BYTES[LOOKS]);
            break;
        }
        case SKIN_FIRST:
            patchColumn(copy, stream, objects.skinFirst, first, end);
            break;
        case BOXES:
            patchColumn(copy, stream, objects.bounds, first, end);
            break;
        case COLUMNS:
            break;
    }
}

bool GLObjectBuffer::outgrows(Column column) const {
    return carries(column) && bytesOf(column) > m_copies[column].grownFor;
}

uint32_t GLObjectBuffer::bytesOf(Column column) const {
    // The looks are never empty, so they always exist to be bound.
    return std::max(m_held.total(), column == LOOKS ? 1u : 0u) * BYTES[column];
}

void GLObjectBuffer::bind() const {
    namespace SSBO = GLBindings::SSBOBindingPoints;
    const auto bind = [](uint32_t point, const Vkm::OpenGL::BufferSpan& span) {
        if (span) Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, point, span);
    };
    bind(SSBO::INSTANCE_MODELS, m_copies[MODELS].stream.span());
    bind(SSBO::INSTANCE_LOOKS, m_copies[LOOKS].stream.span());
    bind(SSBO::INSTANCE_SKIN_BASE, m_copies[SKIN_FIRST].stream.span());
    if (m_boxed) bind(SSBO::INSTANCE_BOXES, m_copies[BOXES].stream.span());
}

} // namespace Vkm::Engine
