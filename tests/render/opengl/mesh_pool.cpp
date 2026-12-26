// Meshes on the graphics card, in the pages of the pool that they share: each holds what it was given, and space is free again once no frame draws it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "vkm_opengl/buffer/fence.h"
#include "vkm_opengl/buffer/stream_ring.h"

#include "asset/gl_mesh.h"
#include "asset/gl_mesh_pool.h"
#include "asset/gl_upload_sizes.h"
#include "frame/draw/gl_draw_list.h"
#include "resource/asset/mesh_asset.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"
#include "render/opengl/uploads.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

MeshAsset posedGrid() {
    MeshAsset grid = gridOf(40);
    grid.lightmapUVs.clear();
    for (uint32_t i = 0; i < grid.vertices.size(); ++i) grid.skin.push_back({{static_cast<uint16_t>(i % 7), 1, 0, 0}, {200, 55, 0, 0}});
    return grid;
}

MeshAsset meshOf(uint32_t count) {
    MeshAsset mesh;
    mesh.vertices.resize(count);
    for (uint32_t i = 0; i < count; ++i) mesh.indices.push_back(i);
    return mesh;
}

} // namespace

TEST("a mesh holds what it was given, put up at once or in pieces, through memory that does not grow with it") {
    const Device device;
    const double bands = 8.0 * BAND_BYTES;
    const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(bands / sizeof(Vertex))));
    const MeshAsset large = gridOf(side);
    MeshAsset bare = gridOf(8);
    bare.lightmapUVs.clear();

    GLMeshPool pool;
    Written written;
    // Puts @p mesh up in pieces of @p most bytes, and checks what went in and how.
    const auto check = [&](const MeshAsset& mesh, uint64_t most) {
        auto put = std::make_unique<GLMesh>(pool);
        // A page it makes is three buffers, laid out as it is made by a word into each.
        const bool     makes = pool.makesPage(mesh);
        const uint64_t laid  = makes ? 3 * sizeof(uint32_t) : 0;
        written.watch(true);
        put->begin(mesh);
        CHECK(put->least() == GLMeshPool::vertexBytes(GLMeshPool::layoutOf(mesh)));
        while (!put->written()) {
            const uint64_t least = put->least();
            const uint64_t done  = put->put(mesh, most);
            CHECK(done >= least);
            CHECK(done <= std::max(most, least));
        }
        CHECK(put->least() == 0u);
        const uint64_t fromCpu = written.fromCpu();
        const uint64_t copied  = written.copied();
        const uint64_t largest = written.largest();
        const uint32_t made    = written.made();
        written.watch(false);

        const std::vector<uint8_t> beside = mesh.skin.empty()
            ? (mesh.lightmapUVs.empty() ? std::vector<uint8_t>(mesh.vertices.size() * sizeof(glm::vec2), 0) : bytesOf(mesh.lightmapUVs))
            : bytesOf(mesh.skin);
        const uint64_t bytes = mesh.vertices.size() * sizeof(Vertex) + beside.size() + mesh.indices.size() * sizeof(uint32_t);
        std::printf("  %zu vertices in pieces of %llu bytes\n", mesh.vertices.size(), static_cast<unsigned long long>(most));
        CHECK(copied == 0u);
        CHECK(fromCpu == bytes + laid);
        CHECK(bytes == GLMeshPool::bytesOf(mesh));
        CHECK(largest <= BAND_BYTES);
        // No write makes a buffer but a page's.
        CHECK(made == (makes ? 3u : 0u));
        const std::array<std::vector<uint8_t>, 3> drawn = drawnOf(*put, mesh.vertices.size());
        CHECK(drawn[0] == bytesOf(mesh.vertices));
        CHECK(drawn[1] == beside);
        CHECK(drawn[2] == bytesOf(mesh.indices));
        return put;
    };
    const auto whole  = check(large, UINT64_MAX);
    const auto pieced = check(large, BAND_BYTES);
    // One with no lightmap coordinates where one with them was, once its space is free, its page kept by another: zeros beside its vertices.
    auto lit = check(gridOf(8), UINT64_MAX);
    const auto keeper = check(gridOf(2), UINT64_MAX);
    const uint32_t litPage = lit->page();
    const int32_t litAt = lit->command(1, 0).baseVertex;
    lit.reset();
    letGo(pool);
    const auto zeros = check(bare, UINT64_MAX);
    CHECK(zeros->page() == litPage);
    CHECK(zeros->command(1, 0).baseVertex == litAt);
    // A few vertices at a time, the same surface in its lightmap.
    for (const MeshAsset& mesh : {gridOf(40), posedGrid()}) {
        const auto once  = check(mesh, UINT64_MAX);
        const auto parts = check(mesh, 600);
        CHECK(once->lightmapped() == !mesh.lightmapUVs.empty());
        CHECK(parts->lightmapped() == once->lightmapped());
        CHECK(glm::all(glm::epsilonEqual(parts->lightmapArea(), once->lightmapArea(), 1e-3f)));
    }
}

TEST("a mesh takes the first free space of its pool, and space and pages are free again once no frame in flight draws them") {
    const Device device;
    GLMeshPool pool;
    // The layout has the one page made with the pool, and the next would be as big.
    const uint64_t without = bufferBytes() - pool.pageBytes(VertexLayout::Static);
    const MeshRange a = pool.reserve(meshOf(30));
    const MeshRange b = pool.reserve(meshOf(60));
    const MeshRange c = pool.reserve(meshOf(30));
    CHECK(c.firstVertex == 90u);
    CHECK(c.firstIndex == 90u);

    // After c while a frame that let b go may be in flight; then where b was, before the space after c.
    pool.remove(b);
    for (uint32_t frame = 0; frame < Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT; ++frame) pool.endFrame();
    const MeshRange held = pool.reserve(meshOf(30));
    CHECK(held.firstVertex == 120u);
    pool.endFrame();
    const MeshRange small = pool.reserve(meshOf(30));
    CHECK(small.firstVertex == b.firstVertex);
    CHECK(small.firstIndex == b.firstIndex);

    // a's, small's and the rest of b's are one run again, from the start.
    pool.remove(a);
    pool.remove(small);
    letGo(pool);
    const MeshRange joined = pool.reserve(meshOf(90));
    CHECK(joined.firstVertex == 0u);
    CHECK(joined.firstIndex == 0u);

    // With the layout's last mesh goes its page, and one with no triangles is still drawn, as nothing.
    for (const MeshRange& range : {c, held, joined}) pool.remove(range);
    letGo(pool);
    CHECK(bufferBytes() == without);
    {
        const GLMesh empty(pool, MeshAsset{});
        REQUIRE(empty.triangles() == 0u);
        Vkm::OpenGL::StreamRing stream;
        GLDrawList list;
        list.instances().push_back(0);
        list.commands().push_back(empty.command(1, 0));
        list.upload(stream);
        list.draw(empty, 0, 1);
        CHECK(glGetError() == GL_NO_ERROR);
    }

    // The page made ahead of need goes with the last one too.
    std::vector<std::unique_ptr<GLMesh>> grids;
    for (int i = 0; i < 4; ++i) grids.push_back(std::make_unique<GLMesh>(pool, gridOf(100)));
    REQUIRE(pool.crowded());
    pool.grow(*pool.crowded());
    grids.clear();
    letGo(pool);
    CHECK(bufferBytes() == without);

    // One alone in its layout, put up again whole a frame at a time, as one made every frame is: each time where no frame in flight may draw it.
    const MeshAsset skinned = posedGrid();
    GLMesh posed(pool, skinned);
    const uint32_t page = posed.page();
    std::vector<int32_t> placed = {posed.command(1, 0).baseVertex};
    Written written;
    written.watch(true);
    const auto again = [&] {
        posed.begin(skinned);
        posed.put(skinned, UINT64_MAX);
        CHECK(posed.page() == page);
        return posed.command(1, 0).baseVertex;
    };
    // The frame that drew the first is in flight till the last of these begins.
    for (uint32_t frame = 0; frame <= Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT; ++frame) {
        const int32_t at = again();
        CHECK(std::find(placed.begin(), placed.end(), at) == placed.end());
        placed.push_back(at);
        pool.endFrame();
    }
    // The first space is free again, and first fit takes it.
    CHECK(again() == placed.front());
    CHECK(written.made() == 0u);
    const std::array<std::vector<uint8_t>, 3> drawn = drawnOf(posed, skinned.vertices.size());
    CHECK(drawn[0] == bytesOf(skinned.vertices));
    CHECK(drawn[1] == bytesOf(skinned.skin));
    CHECK(drawn[2] == bytesOf(skinned.indices));
}

TEST("a mesh pool's page made past PAGE_BYTES of its layout's pages together holds PAGE_BYTES at the most, but for a mesh past it, which takes a page its size") {
    const Device device;
    GLMeshPool pool;
    constexpr uint32_t FIRST = GLMeshPool::FIRST_VERTICES;
    const uint64_t perVertex = GLMeshPool::vertexBytes(VertexLayout::Static);
    static_assert(GLMeshPool::FIRST_INDICES == 4 * FIRST, "a page holds four indices a vertex, which a mesh of one a vertex leaves room in");
    // Pages double, each filled by one mesh, until together they pass PAGE_BYTES; pageBytes() is the size of the next page, as big as they are.
    uint64_t held = pool.pageBytes(VertexLayout::Static);
    REQUIRE(pool.reserve(meshOf(FIRST)).vertexCount == FIRST);
    for (int made = 0; held <= PAGE_BYTES; ++made) {
        REQUIRE(made < 16);
        const uint64_t next     = pool.pageBytes(VertexLayout::Static);
        const auto     vertices = static_cast<uint32_t>(next / (perVertex + 4 * sizeof(uint32_t)));
        REQUIRE(pool.reserve(meshOf(vertices)).vertexCount == vertices);
        held += next;
    }
    // The next page is cut to PAGE_BYTES, both streams alike, and holds nearly all of it.
    const uint64_t cut = pool.pageBytes(VertexLayout::Static);
    pool.grow(VertexLayout::Static);
    CHECK(cut <= PAGE_BYTES);
    CHECK(cut > PAGE_BYTES - perVertex - 4 * sizeof(uint32_t));
    const uint32_t most = static_cast<uint32_t>(PAGE_BYTES / perVertex);
    CHECK(pool.pageBytes(VertexLayout::Static, most + 1, 3) >= (most + 1) * perVertex);
}

TEST("a mesh in a page of the mesh pool of its own draws and shadows as one in the first page does, with the first page's in one frame") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    // The sun behind the square, so its shadow falls toward the eye.
    scene.environment().sky.sunAzimuth = 150.0f;
    const glm::vec3 sun = scene.environment().sunDirection();
    REQUIRE(sun.z < -0.5f);

    // A square facing +Z, @p side cells a side, centered 1 m along +X: the pool's other meshes lie about the origin, so drawn from a wrong place in the pool it would stand elsewhere.
    const auto squareOf = [](uint32_t side) {
        MeshAsset square;
        for (uint32_t y = 0; y <= side; ++y) {
            for (uint32_t x = 0; x <= side; ++x) {
                Vertex vertex{};
                const glm::vec2 at = glm::vec2(x, y) / static_cast<float>(side) - 0.5f;
                vertex.position    = {at.x + 1.0f, at.y, 0.0f};
                vertex.normal      = {0.0f, 0.0f, 1.0f};
                vertex.tangent     = {1.0f, 0.0f, 0.0f, 1.0f};
                square.vertices.push_back(vertex);
            }
        }
        for (uint32_t y = 0; y < side; ++y) {
            for (uint32_t x = 0; x < side; ++x) {
                const uint32_t a = y * (side + 1) + x;
                const uint32_t c = a + side + 1;
                square.indices.insert(square.indices.end(), {a, a + 1, c, a + 1, c + 1, c});
            }
        }
        square.computeAndSetBounds();
        return square;
    };
    // The coarse square shares the first page with the floor; the fine one outgrows a first page, so it takes its own.
    constexpr uint32_t FINE = 260;
    static_assert((FINE + 1) * (FINE + 1) > GLMeshPool::FIRST_VERTICES);
    const MeshHandle coarse = r.add(squareOf(8), "test:coarse");
    const MeshHandle fine   = r.add(squareOf(FINE), "test:fine");

    // One material for both, so the floor's draws and the square's go out together where pages allow.
    const MaterialHandle gray = material(r, "test:gray", glm::vec3(0.6f));
    addFloor(scene, shapes, gray);
    const glm::vec3 middle(0.0f, 1.0f, -1.0f);
    const glm::vec3 scale(2.0f, 2.0f, 1.0f);
    const EntityId square = place(scene, coarse, gray, middle - glm::vec3(scale.x, 0.0f, 0.0f), scale);
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 0.5f, 0.0f});

    // The square in the first page, in its own, then gone.
    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Mesh>(square).mesh = fine; },
        [&] { scene.get<Transform>(square).position.y = -100.0f; },
    });
    REQUIRE(frames.size() == 3u);
    const Rect face   = Rect::around(pixelOf(scene, eye, middle + glm::vec3(0.5f, 0.5f, 0.0f)), 3);
    const Rect shadow = Rect::around(pixelOf(scene, eye, middle - sun * (middle.y / sun.y)), 3);
    const auto seen   = [&](size_t frame, const Rect& at) { return frames[frame].mean(at); };
    std::printf("  the face %.0f, %.0f, gone %.0f; its shadow %.0f, %.0f, gone %.0f\n",
                luminance(seen(0, face)), luminance(seen(1, face)), luminance(seen(2, face)),
                luminance(seen(0, shadow)), luminance(seen(1, shadow)), luminance(seen(2, shadow)));
    CHECK(glm::length(seen(0, face) - seen(2, face)) > 20.0f);
    CHECK(luminance(seen(0, shadow)) < 0.6f * luminance(seen(2, shadow)));
    CHECK(glm::length(seen(1, face) - seen(0, face)) < 4.0f);
    CHECK(glm::length(seen(1, shadow) - seen(0, shadow)) < 4.0f);
}
