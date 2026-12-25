#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "asset/gl_mesh_pool.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

using Vkm::OpenGL::DrawElementsIndirectCommand;

namespace {

namespace Attr = GLBindings::VertexAttributes;

// Vertex buffer binding points, a namespace apart from the locations.
constexpr uint32_t VERTEX_BINDING   = 0;
constexpr uint32_t SKIN_BINDING     = 1;
constexpr uint32_t LIGHTMAP_BINDING = 2;
constexpr uint32_t INSTANCE_BINDING = 4;

// A GL buffer here is sized in 32 bits of bytes.
constexpr uint64_t mostOf(size_t stride) { return UINT32_MAX / stride; }

constexpr uint32_t secondStride(VertexLayout layout) {
    return layout == VertexLayout::Skinned ? sizeof(SkinVertex) : sizeof(glm::vec2);
}

// The names a page of @p layout gives its buffers, as a GPU debugger shows them.
constexpr const char* verticesName(VertexLayout layout) {
    return layout == VertexLayout::Skinned ? "mesh_pool.skinned" : "mesh_pool.static";
}
constexpr const char* secondName(VertexLayout layout) {
    return layout == VertexLayout::Skinned ? "mesh_pool.skin" : "mesh_pool.lightmap";
}

constexpr uint32_t NO_OBJECT = 0;  ///< The object index a draw with no list reads, from m_noObject.

constexpr uint32_t WORD = 0;  ///< What is written to have the driver make what a first write makes.

constexpr VertexLayout LAYOUTS[] = {VertexLayout::Static, VertexLayout::Skinned};  ///< Every layout: a page of each is made with the pool.
static_assert(std::size(LAYOUTS) == static_cast<size_t>(VertexLayout::Count), "every layout listed");

// The attributes of @p layout on @p array, which binds its own buffers to them.
void describe(Vkm::OpenGL::VertexArray& array, VertexLayout layout) {
    using Kind = Vkm::OpenGL::AttributeKind;
    array.setAttribute(Attr::POSITION, VERTEX_BINDING, 3, GL_FLOAT, offsetof(Vertex, position));
    array.setAttribute(Attr::NORMAL, VERTEX_BINDING, 3, GL_FLOAT, offsetof(Vertex, normal));
    array.setAttribute(Attr::UV, VERTEX_BINDING, 2, GL_FLOAT, offsetof(Vertex, uv));
    array.setAttribute(Attr::TANGENT, VERTEX_BINDING, 4, GL_FLOAT, offsetof(Vertex, tangent));
    array.setAttribute(Attr::INSTANCE, INSTANCE_BINDING, 1, GL_UNSIGNED_INT, 0, Kind::Integer);
    array.setDivisor(INSTANCE_BINDING, 1);
    if (layout == VertexLayout::Static) {
        array.setAttribute(Attr::LIGHTMAP_UV, LIGHTMAP_BINDING, 2, GL_FLOAT, 0);
    } else {
        // The weights sum to 1.
        const auto bones   = static_cast<uint32_t>(offsetof(SkinVertex, bones));
        const auto weights = static_cast<uint32_t>(offsetof(SkinVertex, weights));
        array.setAttribute(Attr::BONES, SKIN_BINDING, 4, GL_UNSIGNED_SHORT, bones, Kind::Integer);
        array.setAttribute(Attr::WEIGHTS, SKIN_BINDING, 4, GL_UNSIGNED_BYTE, weights, Kind::Normalized);
    }
}

const Vertex REST_VERTEX{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec2(0.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)};  ///< Each attribute reads (0, 0, 0, 1) from it, as with no buffer.
static_assert(offsetof(Vertex, position) == 0, "the instance and lightmap bindings read the position's zeros");

std::optional<uint32_t> firstFit(SpanList& list, uint32_t count) {
    for (auto span = list.free.begin(); span != list.free.end(); ++span) {
        if (span->size < count) continue;
        const uint32_t offset = span->offset;
        span->offset += count;
        span->size   -= count;
        if (span->size == 0) list.free.erase(span);
        return offset;
    }
    return std::nullopt;
}

void release(SpanList& list, uint32_t offset, uint32_t count) {
    if (count == 0) return;
    auto next = std::lower_bound(
        list.free.begin(),
        list.free.end(),
        offset,
        [](const SpanList::Span& span, uint32_t at) { return span.offset < at; }
    );
    // Joined with the runs it touches, so no two spans could serve one request.
    if (next != list.free.begin()) {
        SpanList::Span& prev = *(next - 1);
        if (prev.offset + prev.size == offset) {
            prev.size += count;
            if (next != list.free.end() && prev.offset + prev.size == next->offset) {
                prev.size += next->size;
                list.free.erase(next);
            }
            return;
        }
    }
    if (next != list.free.end() && offset + count == next->offset) {
        next->offset = offset;
        next->size  += count;
        return;
    }
    list.free.insert(next, {offset, count});
}

// A shorter stream would be read past its end.
bool streamsMatch(const MeshAsset& mesh) {
    const auto vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    if (!mesh.skin.empty() && mesh.skin.size() != mesh.vertices.size()) {
        LOG_ERROR(
            "A skinned mesh has %zu skin entries for %u vertices; it is not drawn",
            mesh.skin.size(),
            vertexCount
        );
        return false;
    }
    if (!mesh.lightmapUVs.empty() && mesh.lightmapUVs.size() != mesh.vertices.size()) {
        LOG_ERROR(
            "A mesh has %zu lightmap coordinates for %u vertices; it is not drawn",
            mesh.lightmapUVs.size(),
            vertexCount
        );
        return false;
    }
    return true;
}

} // namespace

GLMeshPool::Page::Page(
    VertexLayout kind,
    uint32_t vertexCapacity,
    uint32_t indexCapacity,
    const Vkm::OpenGL::Buffer& noObject
)
    : layout(kind)
    , vertices(verticesName(kind), vertexCapacity * uint32_t{sizeof(Vertex)})
    , second(secondName(kind), vertexCapacity * secondStride(kind))
    , indices("mesh_pool.indices", indexCapacity * uint32_t{sizeof(uint32_t)})
    , array(verticesName(kind))
    , vertexSpans{{{0, vertexCapacity}}, vertexCapacity}
    , indexSpans{{{0, indexCapacity}}, indexCapacity} {
    describe(array, kind);
    array.setVertexBuffer(VERTEX_BINDING, vertices.span(), sizeof(Vertex));
    array.setIndexBuffer(indices);
    array.setVertexBuffer(INSTANCE_BINDING, noObject.span(), sizeof(uint32_t));
    const uint32_t beside = kind == VertexLayout::Static ? LIGHTMAP_BINDING : SKIN_BINDING;
    array.setVertexBuffer(beside, second.span(), secondStride(kind));
}

GLMeshPool::GLMeshPool()
    : m_noObject("mesh_pool.no_object", sizeof(NO_OBJECT), &NO_OBJECT)
{
    for (const VertexLayout layout : LAYOUTS) grow(layout);
}

GLMeshPool::~GLMeshPool() = default;

MeshRange GLMeshPool::reserve(const MeshAsset& mesh) {
    const VertexLayout layout = layoutOf(mesh);
    const auto vertexCount    = static_cast<uint32_t>(mesh.vertices.size());
    const auto indexCount     = static_cast<uint32_t>(mesh.indices.size());
    if (vertexCount == 0 || indexCount == 0 || !streamsMatch(mesh)) return MeshRange{layout};

    std::optional<MeshRange> range;
    for (uint32_t page = 0; page < m_pages.size() && !range; ++page) {
        if (!m_pages[page] || m_pages[page]->layout != layout) continue;
        range = placeIn(*m_pages[page], vertexCount, indexCount);
        if (range) range->page = page;
    }
    if (!range) {
        const std::optional<uint32_t> page = makePage(layout, vertexCount, indexCount);
        if (!page) {
            LOG_ERROR(
                "A mesh of %u vertices and %u indices does not fit a page of the mesh pool; it is not drawn",
                vertexCount,
                indexCount
            );
            return MeshRange{layout};
        }
        range       = placeIn(*m_pages[*page], vertexCount, indexCount);
        range->page = *page;
    }
    ++m_pages[range->page]->meshes;
    return *range;
}

std::optional<MeshRange> GLMeshPool::placeIn(Page& page, uint32_t vertices, uint32_t indices) {
    const std::optional<uint32_t> firstVertex = firstFit(page.vertexSpans, vertices);
    if (!firstVertex) return std::nullopt;
    const std::optional<uint32_t> firstIndex = firstFit(page.indexSpans, indices);
    if (!firstIndex) {
        release(page.vertexSpans, *firstVertex, vertices);
        return std::nullopt;
    }
    return MeshRange{page.layout, 0, *firstVertex, vertices, *firstIndex, indices};
}

bool GLMeshPool::makesPage(const MeshAsset& mesh) const {
    const VertexLayout layout = layoutOf(mesh);
    const auto vertexCount    = static_cast<uint32_t>(mesh.vertices.size());
    const auto indexCount     = static_cast<uint32_t>(mesh.indices.size());
    if (vertexCount == 0 || indexCount == 0 || hasRoom(layout, vertexCount, indexCount)) return false;
    return pageSizeFor(layout, vertexCount, indexCount).has_value();
}

std::optional<VertexLayout> GLMeshPool::crowded() const {
    for (const VertexLayout layout : LAYOUTS) {
        if (crowdedWithout(layout, nullptr)) return layout;
    }
    return std::nullopt;
}

uint64_t GLMeshPool::pageBytes(VertexLayout layout, uint32_t vertices, uint32_t indices) const {
    const std::optional<std::pair<uint32_t, uint32_t>> size = pageSizeFor(layout, vertices, indices);
    if (!size) return 0;
    return uint64_t{size->first} * vertexBytes(layout) + uint64_t{size->second} * sizeof(uint32_t);
}

void GLMeshPool::grow(VertexLayout layout, uint32_t vertices, uint32_t indices) {
    const bool made = makePage(layout, vertices, indices).has_value();
    VKM_ASSERT(made, "a page is grown for a mesh a page can hold");
}

VertexLayout GLMeshPool::layoutOf(const MeshAsset& mesh) {
    return mesh.skin.empty() ? VertexLayout::Static : VertexLayout::Skinned;
}

uint64_t GLMeshPool::vertexBytes(VertexLayout layout) {
    return sizeof(Vertex) + secondStride(layout);
}

uint64_t GLMeshPool::bytesOf(const MeshAsset& mesh) {
    return mesh.vertices.size() * vertexBytes(layoutOf(mesh)) + mesh.indices.size() * sizeof(uint32_t);
}

bool GLMeshPool::hasRoom(VertexLayout layout, uint32_t vertices, uint32_t indices) const {
    const auto fits = [](const SpanList& list, uint32_t count) {
        return std::any_of(list.free.begin(), list.free.end(), [&](const SpanList::Span& span) { return span.size >= count; });
    };
    return std::any_of(m_pages.begin(), m_pages.end(), [&](const std::unique_ptr<Page>& page) {
        return page && page->layout == layout && fits(page->vertexSpans, vertices) && fits(page->indexSpans, indices);
    });
}

bool GLMeshPool::crowdedWithout(VertexLayout layout, const Page* without) const {
    uint64_t vertices     = 0;
    uint64_t indices      = 0;
    uint64_t usedVertices = 0;
    uint64_t usedIndices  = 0;
    const auto used = [](const SpanList& list) {
        uint64_t free = 0;
        for (const SpanList::Span& span : list.free) free += span.size;
        return list.capacity - free;
    };
    for (const std::unique_ptr<Page>& page : m_pages) {
        if (!page || page->layout != layout) continue;
        usedVertices += used(page->vertexSpans);
        usedIndices  += used(page->indexSpans);
        if (page.get() == without) continue;
        vertices += page->vertexSpans.capacity;
        indices  += page->indexSpans.capacity;
    }
    return pastFillMark(usedVertices, vertices) || pastFillMark(usedIndices, indices);
}

std::optional<std::pair<uint32_t, uint32_t>> GLMeshPool::pageSizeFor(VertexLayout layout, uint32_t vertices, uint32_t indices) const {
    uint64_t heldVertices = 0;
    uint64_t heldIndices  = 0;
    for (const std::unique_ptr<Page>& page : m_pages) {
        if (!page || page->layout != layout) continue;
        heldVertices += page->vertexSpans.capacity;
        heldIndices  += page->indexSpans.capacity;
    }
    const uint64_t mostVertices = std::min(mostOf(sizeof(Vertex)), mostOf(secondStride(layout)));
    const uint64_t mostIndices  = mostOf(sizeof(uint32_t));
    if (vertices > mostVertices || indices > mostIndices) return std::nullopt;
    uint64_t wantVertices = std::max<uint64_t>({heldVertices, FIRST_VERTICES});
    uint64_t wantIndices  = std::max<uint64_t>({heldIndices, FIRST_INDICES});
    const uint64_t bytes  = wantVertices * vertexBytes(layout) + wantIndices * sizeof(uint32_t);
    if (bytes > PAGE_BYTES) {
        wantVertices = wantVertices * PAGE_BYTES / bytes;
        wantIndices  = wantIndices * PAGE_BYTES / bytes;
    }
    wantVertices = std::min(std::max<uint64_t>(wantVertices, vertices), mostVertices);
    wantIndices  = std::min(std::max<uint64_t>(wantIndices, indices), mostIndices);
    return std::pair{static_cast<uint32_t>(wantVertices), static_cast<uint32_t>(wantIndices)};
}

std::optional<uint32_t> GLMeshPool::makePage(VertexLayout layout, uint32_t vertices, uint32_t indices) {
    const std::optional<std::pair<uint32_t, uint32_t>> size = pageSizeFor(layout, vertices, indices);
    if (!size) return std::nullopt;
    auto made = std::make_unique<Page>(layout, size->first, size->second, m_noObject);
    layOut(*made);
    const auto free = std::find(m_pages.begin(), m_pages.end(), nullptr);
    if (free != m_pages.end()) {
        *free = std::move(made);
        return static_cast<uint32_t>(free - m_pages.begin());
    }
    m_pages.push_back(std::move(made));
    return static_cast<uint32_t>(m_pages.size() - 1);
}

void GLMeshPool::writeVertices(
    const MeshAsset& mesh,
    const MeshRange& range,
    uint32_t first,
    uint32_t count
) {
    if (count == 0) return;
    Page& page = *m_pages[range.page];
    const uint32_t at = range.firstVertex + first;
    writeBands(page.vertices, mesh.vertices.data() + first, count * sizeof(Vertex), at * sizeof(Vertex));
    if (range.layout == VertexLayout::Skinned) {
        const SkinVertex* skin = mesh.skin.data() + first;
        writeBands(page.second, skin, count * sizeof(SkinVertex), at * sizeof(SkinVertex));
    } else {
        // Zero for a mesh with none: the space may hold a removed mesh's.
        const std::vector<glm::vec2> none(mesh.lightmapUVs.empty() ? count : 0, glm::vec2(0.0f));
        const glm::vec2* uvs = mesh.lightmapUVs.empty() ? none.data() : mesh.lightmapUVs.data() + first;
        writeBands(page.second, uvs, count * sizeof(glm::vec2), at * sizeof(glm::vec2));
    }
}

void GLMeshPool::writeIndices(
    const MeshAsset& mesh,
    const MeshRange& range,
    uint32_t first,
    uint32_t count
) {
    if (count == 0) return;
    Page& page = *m_pages[range.page];
    const uint32_t at = range.firstIndex + first;
    writeBands(page.indices, mesh.indices.data() + first, count * sizeof(uint32_t), at * sizeof(uint32_t));
}

void GLMeshPool::layOut(Page& page) {
    for (Vkm::OpenGL::Buffer* buffer : {&page.vertices, &page.second, &page.indices}) writeBands(*buffer, &WORD, sizeof(WORD), 0);
}

void GLMeshPool::writeBands(Vkm::OpenGL::Buffer& buffer, const void* data, uint32_t bytes, uint32_t offset) {
    const auto* from = static_cast<const uint8_t*>(data);
    for (uint32_t done = 0; done < bytes;) {
        const uint32_t band = std::min(BAND_BYTES, bytes - done);
        buffer.update(from + done, band, offset + done);
        done += band;
    }
}

void GLMeshPool::remove(const MeshRange& range) {
    if (range.indexCount == 0) return;
    m_retired.push_back({range});
}

void GLMeshPool::endFrame() {
    for (Retired& retired : m_retired) {
        if (--retired.framesLeft == 0) giveBack(retired.range);
    }
    const auto freed = [](const Retired& retired) { return retired.framesLeft == 0; };
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(), freed), m_retired.end());
}

void GLMeshPool::giveBack(const MeshRange& range) {
    std::unique_ptr<Page>& emptied = m_pages[range.page];
    release(emptied->vertexSpans, range.firstVertex, range.vertexCount);
    release(emptied->indexSpans, range.firstIndex, range.indexCount);
    if (--emptied->meshes > 0) return;
    const VertexLayout layout = emptied->layout;
    const auto alike = [&](const std::unique_ptr<Page>& page) { return page && page->layout == layout; };
    const auto holds = [&](const std::unique_ptr<Page>& page) { return alike(page) && page->meshes > 0; };
    if (std::none_of(m_pages.begin(), m_pages.end(), holds)) {
        // Nothing else lets go of a page made ahead that no mesh entered.
        std::replace_if(m_pages.begin(), m_pages.end(), alike, nullptr);
    } else if (!crowdedWithout(layout, emptied.get())) {
        emptied.reset();
    }
}

void GLMeshPool::draw(const MeshRange& range) const {
    if (range.indexCount == 0) return;
    const auto base = static_cast<int32_t>(range.firstVertex);
    Vkm::OpenGL::VertexArray& array = bind(range.page, m_noObject.span());
    array.drawElementsBaseVertex(GL_TRIANGLES, range.indexCount, range.firstIndex, base);
}

void GLMeshPool::drawIndirect(
    uint32_t page,
    const Vkm::OpenGL::BufferSpan& instances,
    const Vkm::OpenGL::BufferSpan& commands,
    uint32_t first,
    uint32_t count
) const {
    // An empty mesh's range names page 0, which may be gone; its commands draw nothing.
    if (count == 0 || !m_pages[page]) return;
    const auto at    = static_cast<uint32_t>(commands.offset + first * sizeof(DrawElementsIndirectCommand));
    const auto bytes = count * static_cast<uint32_t>(sizeof(DrawElementsIndirectCommand));
    const Vkm::OpenGL::BufferSpan from{commands.buffer, at, bytes};
    bind(page, instances).multiDrawElementsIndirect(GL_TRIANGLES, from);
}

GLRestVertices::GLRestVertices()
    : m_vertex("mesh_pool.rest_vertex", sizeof(Vertex), &REST_VERTEX)
    , m_array("mesh_pool.rest")
{
    describe(m_array, VertexLayout::Static);
    // With a stride of 0, every vertex and instance reads the one vertex.
    for (const uint32_t binding : {VERTEX_BINDING, INSTANCE_BINDING, LIGHTMAP_BINDING}) {
        m_array.setVertexBuffer(binding, m_vertex.span(), 0);
    }
}

Vkm::OpenGL::VertexArray& GLMeshPool::bind(uint32_t page, const Vkm::OpenGL::BufferSpan& instances) const {
    Vkm::OpenGL::VertexArray& array = m_pages[page]->array;
    array.setVertexBuffer(INSTANCE_BINDING, instances, sizeof(uint32_t));
    return array;
}

} // namespace Vkm::Engine
