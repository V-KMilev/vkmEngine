// What goes up to the graphics card as assets come, change and go: ahead of need and over frames, drawn whole at each moment.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"
#include <glm/gtc/epsilon.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_mesh_pool.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "frame/draw/gl_draw_list.h"
#include "gl_shader_constants.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/live_textures.h"
#include "render/opengl/scenery.h"
#include "render/opengl/uploads.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

MeshAsset flatGridOf(uint32_t squares) {
    MeshAsset grid;
    for (uint32_t y = 0; y <= squares; ++y) {
        for (uint32_t x = 0; x <= squares; ++x) {
            Vertex vertex{};
            vertex.position = {static_cast<float>(x), 0.0f, static_cast<float>(y)};
            vertex.normal   = {0.0f, 1.0f, 0.0f};
            grid.vertices.push_back(vertex);
        }
    }
    for (uint32_t y = 0; y < squares; ++y) {
        for (uint32_t x = 0; x < squares; ++x) {
            const uint32_t a = y * (squares + 1) + x;
            const uint32_t c = a + squares + 1;
            grid.indices.insert(grid.indices.end(), {a, c, a + 1, a + 1, c, c + 1});
        }
    }
    return grid;
}

constexpr int SLOWED = 2000;  ///< The most frames a test is given to see what it waits for.

class Order {
    public:
        Order() {
            s_write = std::exchange(glad_glTextureSubImage3D, write);
            s_draw  = std::exchange(glad_glMultiDrawElementsIndirect, draw);
        }

        ~Order() {
            glad_glTextureSubImage3D         = s_write;
            glad_glMultiDrawElementsIndirect = s_draw;
            s_seen.clear();
        }

        Order(const Order& other) = delete;
        Order& operator=(const Order& other) = delete;

        Order(Order && other) = delete;
        Order& operator=(Order && other) = delete;

    public:
        const std::string& seen() const { return s_seen; }
        void clear() { s_seen.clear(); }

    private:
        static void GLAPIENTRY write(
            GLuint texture, GLint level, GLint x, GLint y, GLint z, GLsizei width, GLsizei height, GLsizei depth,
            GLenum format, GLenum type, const void* pixels
        ) {
            s_seen += 'w';
            s_write(texture, level, x, y, z, width, height, depth, format, type, pixels);
        }

        static void GLAPIENTRY draw(GLenum mode, GLenum type, const void* indirect, GLsizei draws, GLsizei stride) {
            s_seen += 'd';
            s_draw(mode, type, indirect, draws, stride);
        }

    private:
        inline static PFNGLTEXTURESUBIMAGE3DPROC         s_write = nullptr;
        inline static PFNGLMULTIDRAWELEMENTSINDIRECTPROC s_draw  = nullptr;
        inline static std::string                        s_seen;
};

// The buffers, vertex arrays and textures the driver holds, among the small names it hands out.
uint32_t objectsHeld() {
    uint32_t held = 0;
    for (GLuint name = 1; name < OBJECT_NAMES; ++name) held += glIsBuffer(name) + glIsVertexArray(name) + glIsTexture(name);
    return held;
}

void stamp(MeshAsset& mesh, float value) {
    for (Vertex& vertex : mesh.vertices) vertex.position.y = value;
    for (glm::vec2& uv : mesh.lightmapUVs) uv.x = value;
}

float stampOf(const GLMesh* drawn, const MeshAsset& asset) {
    if (!drawn) return 0.0f;
    const std::array<std::vector<uint8_t>, 3> held = drawnOf(*drawn, asset.vertices.size());
    std::vector<Vertex>    vertices(asset.vertices.size());
    std::vector<glm::vec2> beside(asset.lightmapUVs.size());
    std::memcpy(vertices.data(), held[0].data(), held[0].size());
    std::memcpy(beside.data(), held[1].data(), held[1].size());
    const float value = vertices.front().position.y;
    const bool whole  = std::all_of(vertices.begin(), vertices.end(), [&](const Vertex& vertex) { return vertex.position.y == value; })
        && std::all_of(beside.begin(), beside.end(), [&](const glm::vec2& uv) { return uv.x == value; })
        && held[2] == bytesOf(asset.indices);
    return whole ? value : -1.0f;
}

float stampOf(const GLAssetTexture* drawn, const TextureAsset& asset) {
    if (!drawn) return 0.0f;
    const GLTexturePlace& place = drawn->place();
    std::vector<uint8_t> held = pixelsOf(place, asset.params);
    const uint32_t last = place.page->shape().levels - 1;
    for (const float channel : readTexels(*place.page, last, place.layer, 4)) held.push_back(static_cast<uint8_t>(channel * 255.0f + 0.5f));
    const bool whole = std::adjacent_find(held.begin(), held.end(), std::not_equal_to<>()) == held.end();
    return whole ? static_cast<float>(held.front()) : -1.0f;
}

float redOf(const GLMaterial& material) {
    static_assert(offsetof(MaterialUBO, albedo) == 0);
    constexpr GLuint BINDING = GLBindings::UBOBindingPoints::MATERIAL;
    material.bind(BINDING);
    GLint buffer = 0;
    GLint64 at   = 0;
    float red    = 0.0f;
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, BINDING, &buffer);
    glGetInteger64i_v(GL_UNIFORM_BUFFER_START, BINDING, &at);
    glGetNamedBufferSubData(static_cast<GLuint>(buffer), static_cast<GLintptr>(at), sizeof(red), &red);
    return red;
}

MaterialAsset redLook(uint32_t value) {
    MaterialAsset asset;
    asset.albedo.x = static_cast<float>(value);
    return asset;
}

} // namespace

TEST("materials whose maps share pages each draw their own, and draw it again where it moved when made at another size") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    // Six colors told apart by which channels are lit.
    const std::array<glm::vec3, 6> colors = {{
        {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f},
    }};
    const auto paint = [](const glm::vec3& color) {
        return [color](uint32_t, uint32_t) { return glm::vec4(color, 1.0f); };
    };
    // Three of the larger size already up, so the six moved to it land at other layers.
    for (int i = 0; i < 3; ++i) texture(r, "test:larger" + std::to_string(i), 8, TextureUsage::Color, paint(glm::vec3(1.0f)));
    std::array<TextureHandle, colors.size()> maps{};
    std::array<glm::vec2, colors.size()>     pixels{};
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 14.0f}, {0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < colors.size(); ++i) {
        maps[i] = texture(r, "test:map" + std::to_string(i), 4, TextureUsage::Color, paint(colors[i]));
        MaterialAsset look;
        look.type          = MaterialType::Unlit;
        look.albedoTexture = maps[i];
        const glm::vec3 at = {2.0f * static_cast<float>(i) - 5.0f, 0.0f, 0.0f};
        place(scene, shapes.cube, r.add(std::move(look), "test:look" + std::to_string(i)), at, glm::vec3(1.5f));
        pixels[i] = pixelOf(scene, eye, at);
    }
    // Which color a pixel shows: a channel is lit past half way from the dimmest to the brightest, as tone and haze lift every channel. White reads as none.
    const auto shown = [&](const Picture& picture, size_t i) {
        const glm::vec3 seen = picture.mean(Rect::around(pixels[i], 3));
        const float dim    = std::min(seen.x, std::min(seen.y, seen.z));
        const float bright = std::max(seen.x, std::max(seen.y, seen.z));
        return glm::vec3(glm::greaterThan(seen - dim, glm::vec3(0.5f * (bright - dim))));
    };
    const std::vector<Picture> frames = screen.shots({[&] {
        // Each made again at twice the size, in the next one's color.
        for (size_t i = 0; i < maps.size(); ++i) {
            const glm::vec3 next = colors[(i + 1) % colors.size()] * 255.0f;
            TextureAsset& map    = r.edit(maps[i]);
            map.params.width  = 8;
            map.params.height = 8;
            map.pixelData     = solid({static_cast<uint8_t>(next.x), static_cast<uint8_t>(next.y), static_cast<uint8_t>(next.z), 255}, 8).pixelData;
            r.commit(maps[i]);
        }
    }});
    // Six of a size in pages of 1, 1, 2 and 4 layers, two past their page's first: each material's block names its layer.
    for (size_t i = 0; i < colors.size(); ++i) CHECK(shown(frames[0], i) == colors[i]);
    for (size_t i = 0; i < colors.size(); ++i) CHECK(shown(frames[1], i) == colors[(i + 1) % colors.size()]);
}

TEST("a texture ahead of need goes up before the frame's draws, which read what it writes, so a driver that keeps one copy of a texture in use has no draw to wait for") {
    Screen screen;
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addEye(screen.scene(), {0.0f, 0.0f, 6.0f}, {0.0f, 0.0f, 0.0f});
    MaterialAsset look;
    look.type = MaterialType::Unlit;
    place(screen.scene(), shapes.cube, r.add(std::move(look), "test:look"), {0.0f, 0.0f, 0.0f});
    Order order;
    TextureHandle map;
    uint32_t both = 0;
    screen.play(static_cast<int>(LIMIT), [&](int frame) {
        // A map nothing draws, added in play, goes up ahead of need beside the frame's draws.
        if (frame == 1) {
            map = r.add(noise(TextureInternalFormat::SRGBA8, 512, 512), "test:map");
        } else {
            const std::string& seen = order.seen();
            const size_t lastWrite  = seen.rfind('w');
            const size_t firstDraw  = seen.find('d');
            if (lastWrite != std::string::npos && firstDraw != std::string::npos) {
                ++both;
                CHECK(lastWrite < firstDraw);
            }
            if (screen.backend().isUploaded(map, r.get(map).version())) screen.finish();
        }
        order.clear();
    });
    CHECK(both > 0u);
}

TEST("a mesh added in play goes up over frames ahead of need, and whole in the frame that an object draws it") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());

    // Grids no object draws, as a terrain's chunks are while it arrives, one of several bands among them, added once nothing covers the frame. One more, once they are up, is drawn on the floor the frame after its add.
    constexpr uint32_t GRIDS   = 24;
    constexpr uint32_t SQUARES = 300;
    std::vector<MeshHandle> grids;
    MeshHandle drawn;
    std::vector<uint32_t> owed;
    uint32_t owedOnceDrawn = 1;
    int drawnAt = 0;
    screen.play(UNDER_WAY + SLOWED, [&](int frame) {
        ResourceManager& r = screen.resources();
        if (drawnAt > 0) {
            owedOnceDrawn = screen.readiness().uploads;
            screen.finish();
        } else if (drawn) {
            const MaterialHandle look = material(r, "test:green", {0.1f, 0.8f, 0.1f});
            place(scene, drawn, look, {-1.0f, 0.05f, 1.0f}, glm::vec3(2.0f / SQUARES));
            drawnAt = frame;
        } else if (!grids.empty()) {
            owed.push_back(screen.readiness().uploads);
            if (owed.size() < 2 || owed.back() > 0) return;
            MeshAsset grid = flatGridOf(SQUARES);
            grid.computeAndSetBounds();
            drawn = r.add(std::move(grid), "test:drawn");
        } else if (frame >= UNDER_WAY && !screen.game().engine().sceneChange().covered()) {
            for (uint32_t i = 0; i < GRIDS; ++i) {
                grids.push_back(r.add(flatGridOf(32), "test:grid" + std::to_string(i)));
            }
            grids.push_back(r.add(flatGridOf(SQUARES), "test:large"));
        }
    }, 16);

    // Owed the frame after the add, never more as they go up, none left at the end. The last is up whole the frame it is drawn.
    REQUIRE(drawnAt > 0);
    REQUIRE(GLMeshPool::bytesOf(screen.resources().get(drawn)) > 2 * BAND_BYTES);
    CHECK(owed.front() > 0u);
    CHECK(std::is_sorted(owed.rbegin(), owed.rend()));
    for (const MeshHandle& grid : grids) CHECK(screen.backend().isUploaded(grid, screen.resources().get(grid).version()));
    CHECK(owedOnceDrawn == 0u);
    CHECK(screen.backend().isUploaded(drawn, screen.resources().get(drawn).version()));
}

TEST("each material draws its own values, however many a frame draws, and no more memory is made than they lie in") {
    Frames frames;
    ResourceManager& r = frames.resources;
    frames.settle();
    const auto drawn = [&](const MaterialHandle& material) { return redOf(*frames.mirror->getMaterial(material)); };

    // Up to FILL_MARK of the first page, by their ids, then one more.
    std::vector<MaterialHandle> materials;
    const auto add = [&] {
        const auto index = static_cast<uint32_t>(materials.size());
        materials.push_back(r.add(redLook(index), "test:look" + std::to_string(index)));
    };
    constexpr auto MARK = static_cast<uint32_t>(FILL_MARK * MATERIALS_PER_PAGE);
    Written written;
    written.watch(true);
    while (materials.empty() || materials.back().id() + 1 < MARK) add();
    frames.settle();
    CHECK(written.made() == 0u);
    add();
    frames.settle();
    CHECK(written.made() == 1u);
    // Onto the second page, up to where the first of them lies on its own.
    while (materials.back().id() < MATERIALS_PER_PAGE + materials.front().id()) add();
    frames.settle();
    CHECK(written.made() == 1u);

    const auto own = [&] {
        size_t count = 0;
        for (size_t i = 0; i < materials.size(); ++i) {
            if (drawn(materials[i]) == static_cast<float>(i)) ++count;
        }
        return count;
    };
    CHECK(own() == materials.size());
    r.remove(materials[1]);
    materials[1] = r.add(redLook(1), "test:another");
    r.edit(materials[2]).albedo.x = 0.5f;
    r.commit(materials[2]);
    frames.settle();
    CHECK(drawn(materials[2]) == 0.5f);
    CHECK(own() == materials.size() - 1);
    CHECK(written.made() == 1u);

    // One drawn, its frame left out of the count. Then more in one frame than a region of the blocks' stream holds, first the last of them, which lies pages past those made.
    const MeshHandle grid = r.add(gridOf(1), "test:grid");
    add();
    frames.show(grid, materials.back());
    frames.pieces(0);
    const size_t before = materials.size();
    while (materials.size() - before <= 2 * BAND_BYTES / sizeof(MaterialUBO)) add();
    REQUIRE(materials.back().id() / MATERIALS_PER_PAGE > 2u);
    for (size_t i = materials.size(); i > before; --i) frames.show(grid, materials[i - 1]);
    written.watch(true);
    frames.pieces(0);
    // Two pages were made before, and the stream is not made larger.
    CHECK(written.made() == materials.back().id() / MATERIALS_PER_PAGE - 1);
    CHECK(own() == materials.size() - 1);
}

TEST("a texture whose changes its commits say lie in regions goes up there alone, each of several since it last did, and whole where one said nothing") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    ResourceManager r;
    constexpr uint32_t SIDE    = 512;
    const TextureHandle handle = r.add(noise(TextureInternalFormat::RGBA8, SIDE, SIDE), "test:weights");
    // Two regions of it carry less than all of it, which goes up otherwise.
    REQUIRE(2 * GLAssetTexture::carriedBytes(r.get(handle), GridRegion{11, 11, 13, 13}) < r.get(handle).pixelData.size());
    mirror.ensureTexture(handle, r);
    const auto redOf = [&](uint32_t x, uint32_t y) {
        const GLTexturePlace& place = mirror.getTexture(handle)->place();
        return static_cast<uint32_t>(readTexels(*place.page, 0, place.layer, 4)[(y * SIDE + x) * 4] * 255.0f + 0.5f);
    };
    const auto paint = [&](uint8_t red) {
        TextureAsset& texture = r.edit(handle);
        for (const size_t at : {2, 7, 12}) texture.pixelData[(at * SIDE + at) * 4] = red;
    };
    for (const uint32_t at : {2u, 7u, 12u}) {
        for (const uint32_t painted : {10u, 15u, 20u}) REQUIRE(redOf(at, at) != painted);
    }
    paint(10);
    r.commit(handle, GridRegion{1, 1, 3, 3});
    mirror.ensureTexture(handle, r);
    CHECK(redOf(2, 2) == 10u);
    CHECK(redOf(12, 12) != 10u);
    CHECK(mirror.isUploaded(handle, r.get(handle).version()));
    // Two commits between two uploads: what each said, and not what lies between.
    paint(15);
    r.commit(handle, GridRegion{1, 1, 3, 3});
    r.commit(handle, GridRegion{11, 11, 13, 13});
    mirror.ensureTexture(handle, r);
    CHECK(redOf(2, 2) == 15u);
    CHECK(redOf(7, 7) != 15u);
    CHECK(redOf(12, 12) == 15u);
    CHECK(mirror.isUploaded(handle, r.get(handle).version()));
    paint(20);
    r.commit(handle);
    mirror.ensureTexture(handle, r);
    for (const uint32_t at : {2u, 7u, 12u}) CHECK(redOf(at, at) == 20u);
}

TEST("textures and meshes changed every frame, small, past a band and a terrain's, seen or not, in play or under the loading screen, are drawn whole from their first copy on, never an older one again, the newest where the eye sees them, and hold back nothing that waits behind them") {
    struct Case {
        bool seen;
        bool covered;
    };
    for (const Case& each : {Case{true, false}, Case{false, false}, Case{true, true}, Case{false, true}}) {
        std::printf("  %s, %s\n", each.seen ? "seen" : "not seen", each.covered ? "under the loading screen" : "in play");
        Frames frames;
        frames.covered = each.covered;
        ResourceManager& r = frames.resources;
        const std::array<MeshHandle, 3> meshes = {
            r.add(gridOf(4), "test:cloth"),
            r.add(gridOf(160), "test:sail"),
            r.add(gridOf(400), "test:terrain")
        };
        const std::array<TextureHandle, 2> maps = {
            r.add(solid({1, 1, 1, 1}, 64), "test:canvas"),
            r.add(solid({1, 1, 1, 1}, 1024), "test:screen")
        };
        REQUIRE(GLMeshPool::bytesOf(r.get(meshes[1])) > BAND_BYTES);
        REQUIRE(GLMeshPool::bytesOf(r.get(meshes[2])) > REGION_BANDS * BAND_BYTES);
        REQUIRE(r.get(maps[1]).pixelData.size() > BAND_BYTES);
        for (const TextureHandle& map : maps) r.edit(map).params.generateMipmaps = true;
        if (each.seen) {
            for (size_t i = 0; i < meshes.size(); ++i) {
                MaterialAsset look;
                look.albedoTexture = maps[i % maps.size()];
                frames.show(meshes[i], r.add(std::move(look), "test:look" + std::to_string(i)));
            }
        }

        // Each frame a newer stamp on all of them, and a piece of the uploads.
        constexpr uint32_t STAMPS = 250;  // What a texel's byte tells apart.
        uint32_t newest = 0;
        std::array<float, meshes.size() + maps.size()> shown{};
        const auto look = [&] {
            for (size_t i = 0; i < shown.size(); ++i) {
                const size_t map = i - meshes.size();
                const float  now = i < meshes.size()
                    ? stampOf(frames.mirror->getMesh(meshes[i]), r.get(meshes[i]))
                    : stampOf(frames.mirror->getTexture(maps[map]), r.get(maps[map]));
                // Not torn, not gone, and not back to one before.
                CHECK(now >= shown[i]);
                if (each.seen && !each.covered) CHECK(now == static_cast<float>(newest));
                shown[i] = now;
            }
        };
        const auto change = [&] {
            ++newest;
            for (const MeshHandle& mesh : meshes) {
                stamp(r.edit(mesh), static_cast<float>(newest));
                r.commit(mesh);
            }
            for (const TextureHandle& map : maps) {
                std::vector<uint8_t>& texels = r.edit(map).pixelData;
                std::fill(texels.begin(), texels.end(), static_cast<uint8_t>(newest));
                r.commit(map);
            }
            frames.pieces(1);
            look();
        };
        change();
        // Behind them: a texture and a mesh of several pieces, and a texture that waits for its page.
        const TextureHandle map  = r.add(noise(TextureInternalFormat::SRGBA8, 1024, 1024), "test:map");
        const MeshHandle    grid = r.add(gridOf(160), "test:grid");
        const TextureHandle tiny = r.add(noise(TextureInternalFormat::SRGBA8, 12, 12), "test:tiny");
        while (newest < STAMPS && !(frames.isUp(map) && frames.isUp(grid) && frames.isUp(tiny))) change();
        std::printf("    those behind up after %u frames\n", newest);
        CHECK(frames.isUp(map));
        CHECK(frames.isUp(grid));
        CHECK(frames.isUp(tiny));
        // They came before, so each has a copy; and each shows a newer one as they change on.
        CHECK(std::all_of(shown.begin(), shown.end(), [](float value) { return value > 0.0f; }));
        const auto before = shown;
        const auto isNewer = [&] { return std::equal(shown.begin(), shown.end(), before.begin(), std::greater<>()); };
        while (newest < STAMPS && !isNewer()) change();
        std::printf("    each newer by frame %u\n", newest);
        CHECK(isNewer());
        // Held still, the newest of each.
        for (uint32_t frame = 0; frame < LIMIT && (frame == 0 || frames.mirror->deferred() > 0); ++frame) {
            frames.pieces(1);
            look();
        }
        for (const float value : shown) CHECK(value == static_cast<float>(newest));
    }
}

TEST("a texture or a mesh changed or removed while it goes up leaves nothing of what it held") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureAsset large = noise(TextureInternalFormat::SRGBA8, 2048, 2048);
    const TextureAsset small = noise(TextureInternalFormat::SRGBA8, 64, 64, 5);
    REQUIRE(large.pixelData.size() > 2 * BAND_BYTES);
    const TextureHandle map = r.add(TextureAsset(small), "test:map");
    const auto give = [&](const TextureAsset& value) {
        TextureAsset& held = r.edit(map);
        held.params    = value.params;
        held.pixelData = value.pixelData;
        r.commit(map);
    };
    const auto shows = [&](const TextureAsset& wanted) {
        GLTexturePages pages(1.0f, frames.uploads->levels);
        const GLAssetTexture whole(pages, wanted);
        const GLAssetTexture* drawn = frames.mirror->getTexture(map);
        return drawn && apart(drawn->place(), whole.place()).empty();
    };
    frames.untilUp(map);
    CHECK(shows(small));
    // Two pieces up, then emptied: nothing is owed, and the small one is drawn on.
    give(large);
    frames.pieces(1);
    frames.pieces(1);
    REQUIRE(frames.mirror->deferred() == 1u);
    give(TextureAsset{});
    for (int frame = 0; frame < 2; ++frame) {
        frames.pieces(1);
        CHECK(frames.mirror->deferred() == 0u);
        CHECK(shows(small));
    }
    // Two pieces up, then another's pixels: they go up whole, the small one drawn till then.
    give(large);
    frames.pieces(1);
    frames.pieces(1);
    const TextureAsset other = noise(TextureInternalFormat::SRGBA8, 2048, 2048, 9);
    give(other);
    for (uint32_t frame = 0; !frames.isUp(map) && frame < LIMIT; ++frame) {
        CHECK(shows(small));
        frames.pieces(1);
    }
    CHECK(shows(other));
    give(large);
    frames.pieces(1);
    frames.pieces(1);
    give(small);
    frames.untilUp(map);
    CHECK(shows(small));
    // Two pieces up, then removed, and one of its slot added.
    give(large);
    frames.pieces(1);
    frames.pieces(1);
    r.remove(map);
    const TextureHandle next = r.add(TextureAsset(small), "test:next");
    REQUIRE(next.id() == map.id());
    frames.untilUp(next);
    CHECK(frames.isUp(next));
    CHECK(!frames.mirror->getTexture(map));
    CHECK(frames.mirror->deferred() == 0u);

    // Removed with some of its pieces up, in a page made for it, it gives back all that it took. The first mesh holds the page that the pool began with.
    r.add(gridOf(2), "test:stays");
    frames.letGo();
    const uint32_t held = objectsHeld();
    const auto givesBack = [&](const auto& handle) {
        for (int frame = 0; frame < 3; ++frame) frames.pieces(1);
        REQUIRE(!frames.isUp(handle));
        REQUIRE(frames.mirror->deferred() == 1u);
        r.remove(handle);
        frames.settle();
        CHECK(frames.mirror->deferred() == 0u);
        frames.letGo();
        CHECK(objectsHeld() == held);
    };
    givesBack(r.add(TextureAsset(large), "test:large"));
    givesBack(r.add(gridOf(300), "test:grid"));
}

TEST("a texture changed in so many places that their writes, each padded, are past what a frame's stream holds goes up ahead of need, and so does what is owed behind it") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map    = r.add(noise(TextureInternalFormat::RGBA8, 1024, 512), "test:map");
    const TextureHandle behind = r.add(noise(TextureInternalFormat::RGBA8, 64, 64), "test:behind");
    frames.settle();
    REQUIRE(frames.isUp(map));
    // Places of 5 by 4 texels with a texel between them, so each stays a region of its own.
    constexpr uint32_t COUNT  = 12700;
    constexpr int32_t  ACROSS = 1024 / 6;
    std::vector<GridRegion> places;
    uint64_t bytes = 0;
    for (int32_t i = 0; i < static_cast<int32_t>(COUNT); ++i) {
        const int32_t x = i % ACROSS * 6;
        const int32_t y = i / ACROSS * 5;
        places.push_back(GridRegion{x, y, x + 4, y + 3});
        bytes += GLAssetTexture::carriedBytes(r.get(map), places.back());
    }
    REQUIRE(places.back().j1 < 512);
    REQUIRE(bytes <= BAND_BYTES);
    REQUIRE(Vkm::OpenGL::StreamRing::roomFor(bytes, COUNT) > uint64_t{REGION_BANDS} * BAND_BYTES);
    const TextureAsset next = noise(TextureInternalFormat::RGBA8, 1024, 512, 5);
    r.edit(map).pixelData = next.pixelData;
    r.commit(map, places);
    r.commit(behind);
    for (uint32_t frame = 0; frame < 8 && !(frames.isUp(map) && frames.isUp(behind)); ++frame) frames.next();
    CHECK(frames.isUp(map));
    CHECK(frames.isUp(behind));
    // Whole, as one that said nothing of where.
    CHECK(pixelsOf(frames.mirror->getTexture(map)->place(), next.params) == next.pixelData);
}

TEST("the revisions move as a mesh goes up or away and as a material draws or cuts otherwise, its maps' uploads among them, and for nothing else: the casters' for what a shadow is cut with alone") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const MeshHandle grid = r.add(gridOf(4), "test:grid");
    const TextureHandle canvas = r.add(noise(TextureInternalFormat::SRGBA8, 64, 64), "test:canvas");
    const TextureHandle holes  = r.add(noise(TextureInternalFormat::SRGBA8, 64, 64, 2), "test:holes");
    const TextureHandle unread = r.add(noise(TextureInternalFormat::SRGBA8, 64, 64, 3), "test:unread");
    const TextureHandle mask   = r.add(noise(TextureInternalFormat::RGBA8, 64, 64, 4), "test:mask");
    MaterialAsset solidLook;
    solidLook.albedoTexture = canvas;
    const MaterialHandle wall = r.add(std::move(solidLook), "test:wall");
    MaterialAsset cutLook;
    cutLook.type          = MaterialType::AlphaMask;
    cutLook.albedoTexture = holes;
    const MaterialHandle leaf = r.add(std::move(cutLook), "test:leaf");
    MaterialAsset clearLook;
    clearLook.type     = MaterialType::Transparent;
    clearLook.albedo.w = 0.5f;
    const MaterialHandle glass = r.add(std::move(clearLook), "test:glass");
    // Whether the looks and casters revisions moved until nothing waits, as "looks casters"; meshed follows the meshes'.
    bool meshed = false;
    const auto moved = [&] {
        const uint64_t meshes  = frames.mirror->meshesRevision();
        const uint64_t looks   = frames.mirror->looksRevision();
        const uint64_t casters = frames.mirror->castersRevision();
        frames.settle();
        CHECK(frames.mirror->deferred() == 0u);
        const int looked = frames.mirror->looksRevision() != looks;
        const int cut    = frames.mirror->castersRevision() != casters;
        meshed = frames.mirror->meshesRevision() != meshes;
        return std::to_string(looked) + " " + std::to_string(cut);
    };
    CHECK(moved() == "1 1");
    CHECK(moved() == "0 0");
    r.commit(unread);
    CHECK(moved() == "0 0");
    CHECK(frames.isUp(unread));
    r.commit(canvas);
    CHECK(moved() == "1 0");
    r.commit(holes);
    CHECK(moved() == "1 1");
    CHECK(!meshed);
    r.commit(grid);
    CHECK(moved() == "1 1");
    CHECK(meshed);
    // An opaque material's color, and what a pane of glass gives off.
    r.edit(wall).albedo.x = 0.5f;
    r.commit(wall);
    CHECK(moved() == "1 0");
    r.edit(glass).emission = glm::vec3(1.0f);
    r.commit(glass);
    CHECK(moved() == "1 0");
    // How much light the pane lets through, by its opacity, then by its transmission and by the mask of that.
    r.edit(glass).albedo.w = 0.25f;
    r.commit(glass);
    CHECK(moved() == "1 1");
    r.edit(glass).albedo.w     = 1.0f;
    r.edit(glass).transmission = 0.5f;
    r.commit(glass);
    CHECK(moved() == "1 1");
    r.edit(glass).transmission = 1.0f;
    r.commit(glass);
    CHECK(moved() == "1 1");
    r.edit(glass).transmissionTexture = mask;
    r.commit(glass);
    CHECK(moved() == "1 1");
    r.commit(mask);
    CHECK(moved() == "1 1");
    // One cut where it was not, its map with it, then no longer.
    r.edit(wall).type = MaterialType::AlphaMask;
    r.commit(wall);
    CHECK(moved() == "1 1");
    r.commit(canvas);
    CHECK(moved() == "1 1");
    r.edit(wall).type = MaterialType::Opaque;
    r.commit(wall);
    CHECK(moved() == "1 1");
    r.remove(unread);
    CHECK(moved() == "0 0");
    r.remove(canvas);
    CHECK(moved() == "1 0");
    r.remove(wall);
    CHECK(moved() == "1 0");
    r.remove(holes);
    CHECK(moved() == "1 1");
    r.remove(leaf);
    CHECK(moved() == "1 1");
    CHECK(!meshed);
    r.remove(grid);
    CHECK(moved() == "1 1");
    CHECK(meshed);
    // Every copy gone with its graph, though the next one brings nothing.
    const uint64_t meshes  = frames.mirror->meshesRevision();
    const uint64_t looks   = frames.mirror->looksRevision();
    const uint64_t casters = frames.mirror->castersRevision();
    frames.mirror->invalidate();
    CHECK(frames.mirror->looksRevision() != looks);
    CHECK(frames.mirror->castersRevision() != casters);
    CHECK(frames.mirror->meshesRevision() != meshes);
}

TEST("a mesh or a material is coming until all that it is drawn with is up, and not as it changes, nor once it is gone") {
    Frames frames;
    ResourceManager& r = frames.resources;
    TextureAsset decoding;
    decoding.loading = true;
    const TextureHandle map = r.add(std::move(decoding), "test:map");
    MaterialAsset bound;
    bound.albedoTexture = map;
    const MaterialHandle look    = r.add(std::move(bound), "test:look");
    const MaterialHandle layered = layeredOf(r, {map}, "test:ground");
    const MeshHandle grid = r.add(gridOf(300), "test:grid");
    std::array<MeshHandle, 3> unread;
    for (size_t i = 0; i < unread.size(); ++i) {
        MeshAsset mesh;
        mesh.loading = true;
        unread[i]    = r.add(std::move(mesh), "test:unread" + std::to_string(i));
    }
    frames.show(unread[0], r.add(MaterialAsset{}, "test:plain"));
    const auto idle = [&] {
        frames.sync();
        frames.end();
    };
    idle();
    for (const MaterialHandle& each : {look, layered}) CHECK(frames.mirror->isComing(each));
    CHECK(frames.mirror->isComing(grid));
    CHECK(!frames.mirror->isComing(MeshHandle{}));
    CHECK(!frames.mirror->isComing(MaterialHandle{}));
    frames.pieces(1);
    CHECK(frames.mirror->isComing(grid));
    // Nothing is left to do for them, and they are coming: the map and the three meshes are not decoded.
    frames.settle();
    const uint64_t meshes = frames.mirror->meshesRevision();
    frames.settle();
    CHECK(frames.mirror->meshesRevision() == meshes);
    for (const MeshHandle& each : unread) {
        CHECK(!frames.mirror->getMesh(each));
        CHECK(frames.mirror->isComing(each));
    }
    CHECK(!frames.mirror->isComing(grid));
    for (const MaterialHandle& each : {look, layered}) {
        CHECK(frames.mirror->getMaterial(each));
        CHECK(frames.mirror->isComing(each));
    }
    // Its arrays are not filled without it, to be made again at its size.
    CHECK(!frames.mirror->getMaterial(layered)->layerMaps()->isFilled());
    changeTo(r, map, redMap(40, 64));
    // Two of the meshes land as AsyncLoaderSystem lands them, and the file of the last turns out to hold none.
    for (const MeshHandle& each : {unread[0], unread[1]}) {
        MeshAsset read = gridOf(4);
        r.swapValue(each, read);
    }
    r.edit(unread[2]).loading = false;
    r.commit(unread[2]);
    idle();
    for (const MaterialHandle& each : {look, layered}) CHECK(frames.mirror->isComing(each));
    frames.settle();
    for (const MaterialHandle& each : {look, layered}) CHECK(!frames.mirror->isComing(each));
    for (const MeshHandle& each : unread) {
        CHECK(!frames.mirror->isComing(each));
        REQUIRE(frames.mirror->getMesh(each));
        CHECK(frames.mirror->getMesh(each)->triangles() == r.get(each).indices.size() / 3);
    }
    CHECK(frames.mirror->meshesRevision() > meshes);
    // Changed, they wait their turns, drawn as they were.
    r.commit(grid);
    r.commit(look);
    r.commit(layered);
    r.commit(map);
    idle();
    CHECK(frames.mirror->deferred() == 4u);
    for (const MaterialHandle& each : {look, layered}) CHECK(!frames.mirror->isComing(each));
    CHECK(!frames.mirror->isComing(grid));
    frames.settle();
    // One whose map has no pixels to put up.
    MaterialAsset broken;
    broken.albedoTexture = r.add(TextureAsset{}, "test:none");
    const MaterialHandle checkered = r.add(std::move(broken), "test:checkered");
    idle();
    CHECK(frames.mirror->isComing(checkered));
    frames.settle();
    CHECK(!frames.mirror->isComing(checkered));
    // Gone before they went up.
    const MeshHandle gone = r.add(gridOf(4), "test:gone");
    idle();
    CHECK(frames.mirror->isComing(gone));
    r.remove(gone);
    idle();
    CHECK(!frames.mirror->isComing(gone));

    // A layered one whose block is up, and its arrays not: what was queued with it is not up either.
    frames.settle();
    const uint64_t before = frames.mirror->queued();
    CHECK(frames.mirror->leftUpTo(before) == 0u);
    const MaterialHandle late = layeredOf(r, {map}, "test:late");
    frames.sync();
    const uint64_t mark = frames.mirror->queued();
    CHECK(frames.mirror->leftUpTo(before) == 0u);
    CHECK(frames.mirror->leftUpTo(mark) > 0u);
    Frames::run(frames.mirror->uploadsJob(), LIMIT);
    REQUIRE(frames.mirror->getMaterial(late));
    CHECK(frames.mirror->deferred() == 1u);
    CHECK(frames.mirror->isComing(late));
    CHECK(frames.mirror->leftUpTo(mark) > 0u);
    // Neutral arrays in the place of its own.
    CHECK(layerReds(*frames.mirror, late) == std::array<uint32_t, MaterialAsset::MAX_LAYERS>({255, 255, 255, 255}));
    const uint64_t drawnAs = frames.mirror->getMaterial(late)->look();
    const uint64_t looks   = frames.mirror->looksRevision();
    const uint64_t casters = frames.mirror->castersRevision();
    Frames::run(frames.mirror->fillsJob(), LIMIT);
    CHECK(frames.mirror->deferred() == 0u);
    CHECK(!frames.mirror->isComing(late));
    CHECK(frames.mirror->leftUpTo(mark) == 0u);
    CHECK(frames.mirror->getMaterial(late)->look() != drawnAs);
    CHECK(frames.mirror->looksRevision() != looks);
    CHECK(frames.mirror->castersRevision() == casters);
    frames.end();
}

TEST("a map that cannot be shown is refused with what is wrong, and draws as a checker or as it did") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle none = r.add(TextureAsset{}, "test:none");
    MaterialAsset look;
    look.albedoTexture = none;
    // As a preview asks, no frame synced before it.
    frames.mirror->ensureDrawn(r.add(gridOf(1), "test:grid"), r.add(std::move(look), "test:look"), r);
    // A pass's state and viewport as it asks what to draw with: an upload draws, so a checker made then would leave its own.
    Vkm::OpenGL::setDefaultState(GL_LESS, GL_FRONT);
    glViewport(1, 2, 3, 4);
    CHECK(frames.mirror->textureOrMissing(none).place().page != nullptr);
    GLint compared = 0, culled = 0, viewport[4] = {};
    glGetIntegerv(GL_DEPTH_FUNC, &compared);
    glGetIntegerv(GL_CULL_FACE_MODE, &culled);
    glGetIntegerv(GL_VIEWPORT, viewport);
    CHECK(compared == GL_LESS);
    CHECK(culled == GL_FRONT);
    CHECK(viewport[0] == 1);
    CHECK(viewport[2] == 3);

    TextureAsset wide = noise(TextureInternalFormat::RGBA8, 2 * MAX_TEXTURE_EDGE, 2);
    CHECK(!findTextureFault(wide).empty());
    const TextureHandle refused = r.add(std::move(wide), "test:wide");
    frames.next();
    CHECK(!frames.mirror->getTexture(refused));
    CHECK(frames.mirror->deferred() == 0u);
    CHECK(countInLog("Texture 'test:wide' cannot be uploaded") == 1);
    const TextureAsset small   = noise(TextureInternalFormat::RGBA8, 4, 4);
    const TextureHandle beside = r.add(TextureAsset(small), "test:small");
    // Its page made first, and then it.
    frames.untilUp(beside);
    REQUIRE(frames.isUp(beside));
    const GLTexturePlace& place = frames.mirror->getTexture(beside)->place();
    const std::vector<uint32_t> held = levelsOf(place).front();
    CHECK(std::equal(held.begin(), held.end(), small.pixelData.begin(), small.pixelData.end()));
    // Half its pixels gone: refused once, what it drew drawn on.
    r.edit(beside).pixelData.resize(32);
    r.commit(beside);
    frames.next();
    r.commit(beside);
    frames.next();
    CHECK(countInLog("Texture 'test:small' cannot be uploaded") == 1);
    CHECK(!frames.isUp(beside));
    REQUIRE(frames.mirror->getTexture(beside));
    CHECK(levelsOf(frames.mirror->getTexture(beside)->place()).front() == held);
    // Its pixels back, and a change said of one: all of it goes up, as what it draws is of before the ones refused.
    const TextureAsset other = noise(TextureInternalFormat::RGBA8, 4, 4, 9);
    r.edit(beside).pixelData = other.pixelData;
    r.commit(beside, GridRegion{0, 0, 0, 0});
    frames.next();
    const std::vector<uint32_t> again = levelsOf(frames.mirror->getTexture(beside)->place()).front();
    CHECK(std::equal(again.begin(), again.end(), other.pixelData.begin(), other.pixelData.end()));
}
