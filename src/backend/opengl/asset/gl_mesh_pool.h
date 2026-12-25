#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/vertex/vertex_array.h"

#include "asset/gl_upload_sizes.h"

namespace Vkm::OpenGL {
    class Buffer;
}

namespace Vkm::Engine {

struct MeshAsset;

/// Which vertex streams a mesh carries, and so which of the pool's vertex arrays draws it.
enum class VertexLayout : uint8_t {
    Static,   ///< Vertex, and its lightmap coordinates in a parallel stream.
    Skinned,  ///< Vertex, and its SkinVertex in a parallel stream.
    Count,
};

/// Where one mesh's vertices and indices sit in a GLMeshPool.
struct MeshRange {
    VertexLayout layout      = VertexLayout::Static;
    uint32_t     page        = 0;  ///< The pool's page that holds it.
    uint32_t     firstVertex = 0;
    uint32_t     vertexCount = 0;
    uint32_t     firstIndex  = 0;
    uint32_t     indexCount  = 0;
};

/**
 * @brief A free list over a buffer measured in elements: first fit, merged on release.
 */
struct SpanList {
    /// One free run of elements.
    struct Span {
        uint32_t offset = 0;
        uint32_t size   = 0;
    };

    std::vector<Span> free;          ///< Free runs, by offset, never adjacent.
    uint32_t          capacity = 0;  ///< Elements the buffer holds.
};

/**
 * @brief Every mesh's vertices and indices, in pages: each a buffer per stream of one VertexLayout and a vertex array over them, so one page's meshes go out in one multi-draw (GLMesh::page).
 */
class GLMeshPool {
    public:
        static constexpr uint32_t FIRST_VERTICES = 1u << 16;  ///< What a layout's first page holds at the least, in vertices.
        static constexpr uint32_t FIRST_INDICES  = 1u << 18;  ///< The same, in indices.

        GLMeshPool();
        ~GLMeshPool();

        GLMeshPool(const GLMeshPool& other) = delete;
        GLMeshPool& operator=(const GLMeshPool& other) = delete;

        GLMeshPool(GLMeshPool && other) = delete;
        GLMeshPool& operator=(GLMeshPool && other) = delete;

    public:
        /**
         * @brief Places @p mesh in free space of a page of its layout, making a page when none has room.
         *
         * writeVertices() and writeIndices() fill it.
         *
         * @param mesh The geometry; a non-empty `skin` puts it in the skinned layout.
         * @return Where it goes; empty for no geometry, a skin or lightmap stream not one entry per vertex, or a mesh larger than a page.
         */
        MeshRange reserve(const MeshAsset& mesh);

        /// Whether reserve() of @p mesh makes a page: no page of its layout has room for it, and a page can hold it.
        bool makesPage(const MeshAsset& mesh) const;

        /// A layout whose meshes fill its pages past FILL_MARK, in vertices or indices, for grow() to make its next page; none while none does.
        std::optional<VertexLayout> crowded() const;

        /**
         * @brief The bytes of the page grow() makes of @p layout, its buffers together.
         *
         * @param layout   Its layout.
         * @param vertices The vertices of the mesh it is made for, none for one made ahead.
         * @param indices  Its indices, the same.
         * @return Zero for a mesh larger than a page.
         */
        uint64_t pageBytes(VertexLayout layout, uint32_t vertices = 0, uint32_t indices = 0) const;

        /**
         * @brief Makes a page of @p layout for the reserve() that takes it: as big as the layout's pages together, and as a mesh of @p vertices and @p indices needs.
         *
         * @param layout   Its layout.
         * @param vertices The vertices of the mesh it is made for, none for one made ahead.
         * @param indices  Its indices, the same.
         */
        void grow(VertexLayout layout, uint32_t vertices = 0, uint32_t indices = 0);

        /// The layout @p mesh goes in: skinned where it carries a skin.
        static VertexLayout layoutOf(const MeshAsset& mesh);

        /// The bytes a vertex of @p layout takes, itself and the stream beside it.
        static uint64_t vertexBytes(VertexLayout layout);

        /// The bytes an upload of @p mesh writes into the pool: its vertices, the stream beside them, its indices.
        static uint64_t bytesOf(const MeshAsset& mesh);

        /**
         * @brief Writes @p count of @p mesh's vertices from @p first into @p range, with their skin or lightmap coordinates.
         *
         * @param mesh  The geometry @p range was placed for.
         * @param range What reserve() returned.
         * @param first The first vertex to write.
         * @param count Vertices to write.
         */
        void writeVertices(const MeshAsset& mesh, const MeshRange& range, uint32_t first, uint32_t count);

        /**
         * @brief Writes @p count of @p mesh's indices from @p first into @p range.
         *
         * @param mesh  The geometry @p range was placed for.
         * @param range What reserve() returned.
         * @param first The first index to write.
         * @param count Indices to write.
         */
        void writeIndices(const MeshAsset& mesh, const MeshRange& range, uint32_t first, uint32_t count);

        /**
         * @brief Gives @p range's space back RETIRE_FRAMES frame ends on (endFrame()).
         *
         * @param range What reserve() returned.
         */
        void remove(const MeshRange& range);

        /**
         * @brief Ends the frame: frees the space removed RETIRE_FRAMES frame ends ago.
         *
         * A page left empty goes too, unless its layout would be crowded without it. With a layout's last mesh go all its pages.
         */
        void endFrame();

        /**
         * @brief Draws one instance of @p range with no instance list, for a program that reads no object index.
         *
         * @param range The mesh to draw.
         */
        void draw(const MeshRange& range) const;

        /**
         * @brief Submits @p count of @p commands from @p first as one multi-draw over @p page.
         *
         * @param page      The page every command's mesh lives in (MeshRange::page).
         * @param instances The object indices the commands' baseInstance address.
         * @param commands  DrawElementsIndirectCommand records, bound as the indirect buffer.
         * @param first     First command to draw.
         * @param count     Commands to draw.
         */
        void drawIndirect(
            uint32_t page,
            const Vkm::OpenGL::BufferSpan& instances,
            const Vkm::OpenGL::BufferSpan& commands,
            uint32_t first,
            uint32_t count
        ) const;

    private:
        /// One layout's buffers and the vertex array over them, and the free space in each.
        struct Page {
            Page(
                VertexLayout kind,
                uint32_t vertexCapacity,
                uint32_t indexCapacity,
                const Vkm::OpenGL::Buffer& noObject
            );

            VertexLayout             layout;
            Vkm::OpenGL::Buffer      vertices;
            Vkm::OpenGL::Buffer      second;       ///< Beside the vertices: their SkinVertex in the skinned layout, their lightmap coordinates in the static one.
            Vkm::OpenGL::Buffer      indices;
            Vkm::OpenGL::VertexArray array;        ///< Over the buffers above; each draw points its instance binding again.
            SpanList                 vertexSpans;
            SpanList                 indexSpans;
            uint32_t                 meshes = 0;   ///< The meshes it holds, a removed one counted until its space is free.
        };

        /// A removed range, held until no frame in flight draws it.
        struct Retired {
            MeshRange range;
            uint32_t  framesLeft = RETIRE_FRAMES;  ///< Frame ends until it is free.
        };

    private:
        /// Where in @p page @p vertices and @p indices fit, reserved; nothing when it has no room for both.
        static std::optional<MeshRange> placeIn(Page& page, uint32_t vertices, uint32_t indices);

        /// Whether a page of @p layout has room for @p vertices and @p indices, as placeIn() finds it.
        bool hasRoom(VertexLayout layout, uint32_t vertices, uint32_t indices) const;

        /// The vertices and indices of a page of @p layout for a mesh of @p vertices and @p indices: as many as the layout's pages together, at least FIRST_VERTICES and FIRST_INDICES, cut alike to PAGE_BYTES but never short of the mesh, at most what a GL buffer's 32-bit size holds; nothing for a mesh past that.
        std::optional<std::pair<uint32_t, uint32_t>> pageSizeFor(VertexLayout layout, uint32_t vertices, uint32_t indices) const;

        /// Whether @p layout's meshes fill its pages past FILL_MARK, of vertices or of indices, @p without's room not counted.
        bool crowdedWithout(VertexLayout layout, const Page* without) const;

        /**
         * @brief Makes a page of @p layout for a mesh of @p vertices and @p indices (pageSizeFor()).
         *
         * @return Its index, or nothing for a mesh larger than a page.
         */
        std::optional<uint32_t> makePage(VertexLayout layout, uint32_t vertices, uint32_t indices);

        /// Has the driver lay out each of @p page's buffers now, by a word written to the start of each, so no later write pays for it.
        static void layOut(Page& page);

        /// Write @p bytes of @p data into @p buffer at @p offset, a band at a time.
        static void writeBands(Vkm::OpenGL::Buffer& buffer, const void* data, uint32_t bytes, uint32_t offset);

        /// Frees @p range's space, and lets go of what endFrame() says goes with it.
        void giveBack(const MeshRange& range);

        /// @p page's vertex array, fed @p instances behind the object index for its next draw.
        Vkm::OpenGL::VertexArray& bind(uint32_t page, const Vkm::OpenGL::BufferSpan& instances) const;

    private:
        Vkm::OpenGL::Buffer                m_noObject;  ///< One zero, behind location 4 for a draw with no list.
        std::vector<std::unique_ptr<Page>> m_pages;     ///< By MeshRange::page; null where one went, for the next made.
        std::vector<Retired>               m_retired;   ///< What remove() let go of, the first first.
};

/**
 * @brief A vertex array of the static layout whose every binding reads one vertex at rest.
 *
 * Each attribute reads (0, 0, 0, 1), as it would with no buffer. A draw that makes its own vertices draws through it when its program also draws meshes. The program then meets the same vertex input as in a mesh's draw, so the driver builds it once and not again for this draw.
 */
class GLRestVertices {
    public:
        GLRestVertices();
        ~GLRestVertices() = default;

        GLRestVertices(const GLRestVertices& other) = delete;
        GLRestVertices& operator=(const GLRestVertices& other) = delete;

        GLRestVertices(GLRestVertices && other) = delete;
        GLRestVertices& operator=(GLRestVertices && other) = delete;

    public:
        /// The array to draw through.
        const Vkm::OpenGL::VertexArray& array() const { return m_array; }

    private:
        Vkm::OpenGL::Buffer      m_vertex;  ///< The one vertex, read by every binding.
        Vkm::OpenGL::VertexArray m_array;
};

} // namespace Vkm::Engine
