// What the asset mirror puts on the GPU: textures in shared pages, meshes in the mesh pool, materials' blocks and layer arrays, whole or a piece at a time.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/packing.hpp>

#include "vkm_opengl/buffer/fence.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_mesh_pool.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/settings/environment.h"
#include "gl_shader_constants.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "frame/draw/gl_draw_list.h"
#include "resource/asset/font_asset.h"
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

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t SIDE_X = 4;
constexpr uint32_t SIDE_Y = 2;

template<typename Value>
TextureAsset halfTexture(TextureInternalFormat format, uint32_t levels, Value&& value) {
    TextureAsset texture;
    texture.params.width          = SIDE_X;
    texture.params.height         = SIDE_Y;
    texture.params.internalFormat = format;
    texture.params.mipLevels      = levels;
    const uint32_t channels = channelsOf(format);
    for (uint32_t level = 0; level < levels; ++level) {
        for (uint32_t t = 0; t < mipExtent(SIDE_X, level) * mipExtent(SIDE_Y, level); ++t) {
            for (uint32_t c = 0; c < channels; ++c) {
                const uint16_t half = glm::packHalf1x16(value(level, t, c));
                const auto* bytes   = reinterpret_cast<const uint8_t*>(&half);
                texture.pixelData.insert(texture.pixelData.end(), bytes, bytes + sizeof(half));
            }
        }
    }
    return texture;
}

TextureAsset solid(const std::array<uint8_t, 4>& color, uint32_t side = 4) {
    TextureAsset texture;
    texture.params.width           = side;
    texture.params.height          = side;
    texture.params.internalFormat  = TextureInternalFormat::RGBA8;
    texture.params.generateMipmaps = false;
    for (uint32_t texel = 0; texel < side * side; ++texel) {
        texture.pixelData.insert(texture.pixelData.end(), color.begin(), color.end());
    }
    return texture;
}

// Its chain is built at upload.
TextureAsset noise(TextureInternalFormat format, uint32_t width, uint32_t height, uint32_t seed = 1) {
    TextureAsset texture;
    texture.params.width          = width;
    texture.params.height         = height;
    texture.params.internalFormat = format;
    const size_t bytes = static_cast<size_t>(width) * height * channelsOf(format);
    for (size_t i = 0; i < bytes; ++i) texture.pixelData.push_back(static_cast<uint8_t>((i + seed) * 2654435761u >> 24));
    return texture;
}

TextureAsset carried(TextureInternalFormat format, uint32_t width, uint32_t height) {
    TextureAsset texture;
    texture.params.width          = width;
    texture.params.height         = height;
    texture.params.internalFormat = format;
    texture.params.mipLevels      = mipChainLength(width, height);
    for (uint32_t level = 0; level < texture.params.mipLevels; ++level) {
        const uint64_t bytes = textureLevelBytes(texture.params, level);
        for (uint64_t i = 0; i < bytes; ++i) texture.pixelData.push_back(static_cast<uint8_t>((i + level) * 2654435761u >> 24));
    }
    return texture;
}

// A grid of @p squares a side, its lightmap coordinates spread over all but its first row, which holds no area there.
MeshAsset gridOf(uint32_t squares) {
    MeshAsset grid;
    for (uint32_t y = 0; y <= squares; ++y) {
        for (uint32_t x = 0; x <= squares; ++x) {
            Vertex vertex{};
            vertex.position = {static_cast<float>(x), static_cast<float>(x * y % 3), static_cast<float>(y)};
            vertex.normal   = {0.0f, 1.0f, 0.0f};
            grid.vertices.push_back(vertex);
            grid.lightmapUVs.push_back(glm::vec2(x, y < 2 ? 0 : y) / static_cast<float>(squares));
        }
    }
    for (uint32_t y = 0; y < squares; ++y) {
        for (uint32_t x = 0; x < squares; ++x) {
            const uint32_t a = y * (squares + 1) + x;
            const uint32_t c = a + squares + 1;
            grid.indices.insert(grid.indices.end(), {a, c, a + 1, a + 1, c, c + 1});
        }
    }
    grid.computeAndSetBounds();
    return grid;
}

MeshAsset posedGrid() {
    MeshAsset grid = gridOf(40);
    grid.lightmapUVs.clear();
    for (uint32_t i = 0; i < grid.vertices.size(); ++i) grid.skin.push_back({{static_cast<uint16_t>(i % 7), 1, 0, 0}, {200, 55, 0, 0}});
    return grid;
}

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

MeshAsset meshOf(uint32_t count) {
    MeshAsset mesh;
    mesh.vertices.resize(count);
    for (uint32_t i = 0; i < count; ++i) mesh.indices.push_back(i);
    return mesh;
}

constexpr int SLOWED = 2000;  ///< The most frames a test is given to see what it waits for.

std::array<std::vector<uint8_t>, 3> drawnOf(const GLMesh& put, size_t vertices) {
    // Drawn only for the buffers it binds, rasterizing nothing, as the bound program and target are the last upload's.
    glEnable(GL_RASTERIZER_DISCARD);
    put.draw();
    glDisable(GL_RASTERIZER_DISCARD);
    const auto bytesOf = [](GLuint buffer, size_t at, size_t bytes) {
        std::vector<uint8_t> read(bytes);
        glGetNamedBufferSubData(buffer, static_cast<GLintptr>(at), static_cast<GLsizeiptr>(bytes), read.data());
        return read;
    };
    const auto bufferOf = [](GLuint attribute) {
        GLint buffer = 0;
        glGetVertexAttribiv(attribute, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &buffer);
        return static_cast<GLuint>(buffer);
    };
    GLint indices = 0;
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &indices);
    const Vkm::OpenGL::DrawElementsIndirectCommand draw = put.command(1, 0);
    const auto first = static_cast<size_t>(draw.baseVertex);
    const size_t beside = put.isSkinned() ? sizeof(SkinVertex) : sizeof(glm::vec2);
    return {
        bytesOf(bufferOf(GLBindings::VertexAttributes::POSITION), first * sizeof(Vertex), vertices * sizeof(Vertex)),
        bytesOf(bufferOf(put.isSkinned() ? GLBindings::VertexAttributes::BONES : GLBindings::VertexAttributes::LIGHTMAP_UV), first * beside, vertices * beside),
        bytesOf(static_cast<GLuint>(indices), draw.firstIndex * sizeof(uint32_t), draw.count * sizeof(uint32_t)),
    };
}

template<typename Value>
std::vector<uint8_t> bytesOf(const std::vector<Value>& values) {
    const auto* at = reinterpret_cast<const uint8_t*>(values.data());
    return {at, at + values.size() * sizeof(Value)};
}

class Written {
    public:
        Written() {
            s_subData = std::exchange(glad_glNamedBufferSubData, subData);
            s_copy    = std::exchange(glad_glCopyNamedBufferSubData, copy);
            s_create  = std::exchange(glad_glCreateBuffers, create);
        }

        ~Written() {
            glad_glNamedBufferSubData     = s_subData;
            glad_glCopyNamedBufferSubData = s_copy;
            glad_glCreateBuffers          = s_create;
            watch(false);
        }

        Written(const Written& other) = delete;
        Written& operator=(const Written& other) = delete;

        Written(Written && other) = delete;
        Written& operator=(Written && other) = delete;

    public:
        void watch(bool on) {
            s_watching = on;
            s_fromCpu  = 0;
            s_copied   = 0;
            s_largest  = 0;
            s_made     = 0;
        }

        uint64_t fromCpu() const { return s_fromCpu; }
        uint64_t copied() const { return s_copied; }
        uint64_t largest() const { return s_largest; }
        uint32_t made() const { return s_made; }

    private:
        static void GLAPIENTRY subData(GLuint buffer, GLintptr offset, GLsizeiptr size, const void* data) {
            if (s_watching) {
                s_fromCpu += static_cast<uint64_t>(size);
                s_largest = std::max(s_largest, static_cast<uint64_t>(size));
            }
            s_subData(buffer, offset, size, data);
        }

        static void GLAPIENTRY copy(GLuint from, GLuint to, GLintptr fromOffset, GLintptr toOffset, GLsizeiptr size) {
            if (s_watching) {
                s_copied += static_cast<uint64_t>(size);
                s_largest = std::max(s_largest, static_cast<uint64_t>(size));
            }
            s_copy(from, to, fromOffset, toOffset, size);
        }

        static void GLAPIENTRY create(GLsizei count, GLuint* buffers) {
            if (s_watching) s_made += static_cast<uint32_t>(count);
            s_create(count, buffers);
        }

    private:
        inline static PFNGLNAMEDBUFFERSUBDATAPROC     s_subData = nullptr;
        inline static PFNGLCOPYNAMEDBUFFERSUBDATAPROC s_copy    = nullptr;
        inline static PFNGLCREATEBUFFERSPROC          s_create  = nullptr;

        inline static bool     s_watching = false;
        inline static uint64_t s_fromCpu  = 0;
        inline static uint64_t s_copied   = 0;
        inline static uint64_t s_largest  = 0;
        inline static uint32_t s_made     = 0;
};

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

constexpr uint32_t LIMIT = 256;  ///< The most frames a test waits on work, so work that never ends fails rather than hangs.

// A clock that stands still, so FrameWork counts every piece free and a frame runs all its jobs.
FrameWork::TimePoint stillClock() {
    return {};
}

struct Frames {
    const Device                   device;
    ResourceManager                resources;
    std::optional<GLAssetPrograms> uploads;
    GLSpentTextures                spent;
    std::optional<GLAssetMirror>   mirror;
    RenderObjects                  objects;
    std::vector<MaterialHandle>    decals;           ///< The materials that the view's decals lay.
    FrameWork                      work{&stillClock};
    FrameLane                      lane;
    bool                           covered = false;  ///< Whether the loading screen hides the frames.

    Frames() {
        Vkm::OpenGL::setShaderSources(shaderSources());
        uploads.emplace();
        mirror.emplace(*uploads, spent);
        lane.add({spent, &GLSpentTextures::next, &GLSpentTextures::run}, 0, "Spent");
        lane.add(mirror->uploadsJob(), 2, "Uploads");
        lane.add(mirror->fillsJob(), 2, "Fills");
    }

    void show(const MeshHandle& mesh, const MaterialHandle& look) {
        const auto object = static_cast<uint32_t>(objects.visible.size());
        objects.draws.resize(object + 1);
        objects.draws[object].mesh     = mesh;
        objects.draws[object].material = look;
        objects.visible.push_back(object);
        objects.scene.push_back(object);
    }

    void sync() {
        LoadingFrame loading;
        loading.opacity = 1.0f;
        RenderView view;
        view.objects                = &objects;
        view.work                   = &work;
        view.lists.decals.materials = &decals;
        if (covered) view.loading = &loading;
        work.beginFrame(stillClock(), FrameWork::DEFAULT_REFRESH, covered);
        mirror->sync(view, resources);
    }

    void end() {
        mirror->endFrame();
        spent.endFrame();
    }

    void next() {
        sync();
        work.run(lane);
        end();
    }

    std::vector<uint8_t> pieces(uint32_t count) {
        sync();
        run({spent, &GLSpentTextures::next, &GLSpentTextures::run}, LIMIT);
        std::vector<uint8_t> meters;
        const FrameJob job = mirror->uploadsJob();
        for (uint32_t piece = 0; piece < count; ++piece) {
            const std::optional<FrameJob::Piece> next = job.next();
            if (!next) break;
            meters.push_back(next->meter);
            job.run(UINT64_MAX);
        }
        run(mirror->fillsJob(), LIMIT);
        end();
        return meters;
    }

    void fills(uint32_t count) {
        sync();
        run({spent, &GLSpentTextures::next, &GLSpentTextures::run}, LIMIT);
        run(mirror->uploadsJob(), LIMIT);
        run(mirror->fillsJob(), count);
        end();
    }

    static void run(const FrameJob& job, uint32_t count) {
        for (uint32_t piece = 0; piece < count && job.next(); ++piece) job.run(UINT64_MAX);
    }

    template<typename Asset>
    bool isUp(const Handle<Asset>& handle) const {
        return mirror->isUploaded(handle, resources.get(handle).version());
    }

    template<typename Asset>
    uint32_t untilUp(const Handle<Asset>& handle) {
        uint32_t frames = 0;
        while (!isUp(handle) && frames < LIMIT) {
            next();
            ++frames;
        }
        return frames;
    }

    void settle() {
        for (uint32_t frame = 0; frame < LIMIT && (frame == 0 || mirror->deferred() > 0); ++frame) next();
    }

    void letGo() {
        for (uint32_t frame = 0; frame < LIMIT && (frame < RETIRE_FRAMES || spent.count() > 0); ++frame) next();
    }
};

template<typename Pool>
void letGo(Pool& pool) {
    for (uint32_t frame = 0; frame < RETIRE_FRAMES; ++frame) pool.endFrame();
}

std::vector<std::vector<uint32_t>> levelsOf(const GLTexturePlace& place) {
    std::vector<std::vector<uint32_t>> levels;
    for (uint32_t level = 0; level < place.page->shape().levels; ++level) {
        std::vector<uint32_t> bytes;
        for (const float texel : readTexels(*place.page, level, place.layer, 4)) bytes.push_back(static_cast<uint32_t>(texel * 255.0f + 0.5f));
        levels.push_back(std::move(bytes));
    }
    return levels;
}

std::string apart(const GLTexturePlace& place, const GLTexturePlace& wanted) {
    const auto sizeOf = [](const Vkm::OpenGL::TextureShape& shape) {
        const std::string side = std::to_string(shape.width) + " x " + std::to_string(shape.height);
        return side + ", " + std::to_string(shape.levels) + " levels";
    };
    const std::string size = sizeOf(place.page->shape());
    const std::string due  = sizeOf(wanted.page->shape());
    if (size != due) return size + ", not " + due;
    const std::vector<std::vector<uint32_t>> held = levelsOf(place);
    const std::vector<std::vector<uint32_t>> want = levelsOf(wanted);
    uint32_t count = 0;
    std::string first;
    for (uint32_t level = 0; level < held.size(); ++level) {
        const uint32_t width = mipExtent(place.page->shape().width, level);
        for (size_t i = 0; i < held[level].size(); ++i) {
            if (held[level][i] == want[level][i] || count++ > 0) continue;
            const size_t texel = i / 4;
            first += "level " + std::to_string(level);
            first += " texel " + std::to_string(texel % width) + ", " + std::to_string(texel / width);
            first += " channel " + std::to_string(i % 4) + " holds " + std::to_string(held[level][i]);
            first += ", not " + std::to_string(want[level][i]);
        }
    }
    return count == 0 ? "" : std::to_string(count) + " channels apart, the first: " + first;
}

std::vector<uint8_t> pixelsOf(const GLTexturePlace& place, const TextureParams& params) {
    std::vector<uint8_t> held;
    const auto layer = static_cast<GLint>(place.layer);
    for (uint32_t level = 0; level < params.mipLevels; ++level) {
        std::vector<uint8_t> bytes(textureLevelBytes(params, level));
        const auto at     = static_cast<GLint>(level);
        const auto width  = static_cast<GLsizei>(mipExtent(params.width, level));
        const auto height = static_cast<GLsizei>(mipExtent(params.height, level));
        const auto size   = static_cast<GLsizei>(bytes.size());
        if (isCompressedFormat(params.internalFormat)) {
            glGetCompressedTextureSubImage(place.page->id(), at, 0, 0, layer, width, height, 1, size, bytes.data());
        } else {
            const GLenum layout = uploadLayoutOf(params.internalFormat);
            glGetTextureSubImage(place.page->id(), at, 0, 0, layer, width, height, 1, layout, uploadTypeOf(params.internalFormat), size, bytes.data());
        }
        held.insert(held.end(), bytes.begin(), bytes.end());
    }
    return held;
}

// The bytes of the buffers the context holds, among the small names it hands out.
uint64_t bufferBytes() {
    uint64_t bytes = 0;
    // A driver gives names from 1 on.
    for (GLuint name = 1; name < 4096; ++name) {
        if (!glIsBuffer(name)) continue;
        GLint64 size = 0;
        glGetNamedBufferParameteri64v(name, GL_BUFFER_SIZE, &size);
        bytes += static_cast<uint64_t>(size);
    }
    return bytes;
}

// The buffers, vertex arrays and textures the driver holds, among the small names it hands out.
uint32_t objectsHeld() {
    uint32_t held = 0;
    for (GLuint name = 1; name < OBJECT_NAMES; ++name) held += glIsBuffer(name) + glIsVertexArray(name) + glIsTexture(name);
    return held;
}

uint32_t redAt(const GLTexturePlace& place) {
    const std::vector<float> texel = readTexels(*place.page, 0, place.layer, 4);
    return static_cast<uint32_t>(texel[0] * 255.0f + 0.5f);
}

GLuint albedoArrayOf(const GLAssetMirror& mirror, const MaterialHandle& material) {
    mirror.getMaterial(material)->bindTextures(mirror);
    glActiveTexture(GL_TEXTURE0 + GLBindings::LayerTextureSlots::COLOR);
    GLint array = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array);
    return static_cast<GLuint>(array);
}

std::array<uint32_t, MaterialAsset::MAX_LAYERS> layerReds(const GLAssetMirror& mirror, const MaterialHandle& material) {
    std::array<uint32_t, MaterialAsset::MAX_LAYERS> reds{};
    const GLuint array = albedoArrayOf(mirror, material);
    if (array == 0) return reds;
    for (uint32_t layer = 0; layer < reds.size(); ++layer) {
        std::array<uint8_t, 4> texel{};
        glGetTextureSubImage(array, 0, 0, 0, static_cast<GLint>(layer), 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(texel), texel.data());
        reds[layer] = texel[0];
    }
    return reds;
}

// A color texture of @p side texels a side, its red @p red as it is stored.
TextureAsset redMap(uint8_t red, uint32_t side) {
    TextureAsset map = solid({red, 0, 0, 255}, side);
    map.params.internalFormat = TextureInternalFormat::SRGBA8;
    return map;
}

void changeTo(ResourceManager& resources, const TextureHandle& handle, TextureAsset value) {
    TextureAsset& held = resources.edit(handle);
    held.params    = value.params;
    held.pixelData = std::move(value.pixelData);
    held.loading   = false;
    resources.commit(handle);
}

MaterialHandle layeredOf(ResourceManager& resources, const std::vector<TextureHandle>& maps, const std::string& name) {
    MaterialAsset ground;
    for (size_t i = 0; i < maps.size(); ++i) {
        MaterialAsset layer;
        layer.albedoTexture = maps[i];
        ground.layers[i]    = resources.add(std::move(layer), name + std::to_string(i));
    }
    return resources.add(std::move(ground), name);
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

} // namespace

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

TEST("a half-float texture reaches the GPU as it is held: light past 1 at every level, and one channel read as gray") {
    const Device device;

    // Exact as halves: whole numbers below 2048, and 60000, a multiple of the 32 they step by up there.
    const auto light = [](uint32_t level, uint32_t texel, uint32_t channel) {
        if (level == 0 && texel == 0 && channel == 0) return 60000.0f;
        return static_cast<float>(256 * (level + 1) + texel * 4 + channel);
    };
    const TextureAsset sky = halfTexture(TextureInternalFormat::RGBA16F, 3, light);
    REQUIRE(findTextureFault(sky).empty());
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLAssetTexture uploadedSky(pages, sky);
    REQUIRE(uploadedSky.written());
    const GLTexturePlace& skyAt = uploadedSky.place();
    for (uint32_t level = 0; level < 3; ++level) {
        const std::vector<float> held = readTexels(*skyAt.page, level, skyAt.layer, 4);
        std::vector<float> wanted;
        for (uint32_t i = 0; i < held.size(); ++i) wanted.push_back(light(level, i / 4, i % 4));
        CHECK(held == wanted);
    }

    const auto height = [](uint32_t, uint32_t texel, uint32_t) { return static_cast<float>(texel) / 8.0f; };
    const TextureAsset ground = halfTexture(TextureInternalFormat::R16F, 1, height);
    const GLAssetTexture uploadedGround(pages, ground);
    const GLTexturePlace& groundAt = uploadedGround.place();
    const std::vector<float> held  = readTexels(*groundAt.page, 0, groundAt.layer, 1);
    for (uint32_t texel = 0; texel < held.size(); ++texel) CHECK(held[texel] == height(0, texel, 0));
    GLint swizzle[4] = {};
    glGetTextureParameteriv(groundAt.page->id(), GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    CHECK(swizzle[0] == GL_RED);
    CHECK(swizzle[1] == GL_RED);
    CHECK(swizzle[2] == GL_RED);
    CHECK(swizzle[3] == GL_ONE);
}

TEST("textures of one size share pages, which grow with them and go with the last of them") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const TextureAsset small = solid({1, 0, 0, 255});
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(small.params);
    const GLAssetTexture other(pages, solid({1, 0, 0, 255}, 8));
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    for (int i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    // Pages of 1, 1 and 2 layers, all taken: the next, of 4, is made ahead, and stays while a texture of the kind is held.
    REQUIRE(pages.crowded());
    pages.grow(*pages.crowded());
    REQUIRE(pages.pageCount() == 5u);
    held.resize(1);
    letGo(pages);
    CHECK(pages.layersOf(kind) == 1u + 4u);
    held.clear();
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);
    CHECK(pages.pageCount() == 1u);

    // Three pages again, the last two textures sharing the third.
    for (uint8_t i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, solid({i, 0, 0, 255})));
    REQUIRE(pages.pageCount() == 4u);
    REQUIRE(held[2]->place().page == held[3]->place().page);
    const GLTexturePlace freed = held[2]->place();
    held[2].reset();
    // Held while the frame that let it go may be in flight.
    for (uint32_t frame = 0; frame < Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT; ++frame) {
        pages.endFrame();
        CHECK(pages.grows(kind));
    }
    pages.endFrame();
    CHECK(!pages.grows(kind));
    auto taker = std::make_unique<GLAssetTexture>(pages, solid({99, 0, 0, 255}));
    CHECK(taker->place() == freed);
    CHECK(redAt(freed) == 99);
    CHECK(redAt(held[3]->place()) == 3);
    // With one of the third page's gone too, the kind is not past FILL_MARK without the second page, so that page goes once free; the others stay.
    const GLTexturePlace first = held[0]->place();
    held[3].reset();
    held[1].reset();
    CHECK(pages.pageCount() == 4u);
    letGo(pages);
    CHECK(pages.pageCount() == 3u);
    CHECK(held[0]->place() == first);
    CHECK(redAt(first) == 0);

    // Made again at another size, the last of its kind moves to that size's pages; at its own size it stays.
    taker.reset();
    GLAssetTexture& moved = *held[0];
    moved.update(solid({20, 0, 0, 255}, 8));
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);
    CHECK(moved.place().page->width() == 8);
    CHECK(redAt(moved.place()) == 20);
    const GLTexturePlace there = moved.place();
    moved.update(solid({30, 0, 0, 255}, 8));
    CHECK(moved.place() == there);
    CHECK(redAt(there) == 30);

    // Pages stop doubling at the layers an array is promised. Taken unfilled: 1, 1, 2 ... MOST_LAYERS / 2 hold MOST_LAYERS, then a page holds MOST_LAYERS, and the one after it no more.
    CHECK(GLTexturePages::mostLayers(kind) == GLTexturePages::MOST_LAYERS);
    std::vector<GLTexturePlace> taken;
    for (uint32_t i = 0; i < 2 * GLTexturePages::MOST_LAYERS + 1; ++i) taken.push_back(pages.allocate(kind));
    CHECK(pages.layersOf(kind) == 3 * GLTexturePages::MOST_LAYERS);
    CHECK(taken.back().page->layers() == GLTexturePages::MOST_LAYERS);
    for (const GLTexturePlace& place : taken) pages.release(place);
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);

    // A 2048 texel RGBA8 chain: as many as PAGE_BYTES holds whole, and pages of them that stop doubling there.
    GLTexturePages::Kind large = kind;
    large.width  = 2048;
    large.height = 2048;
    large.levels = 12;
    uint64_t chain = 0;
    for (uint32_t level = 0; level < large.levels; ++level) chain += uint64_t(4) * (2048 >> level) * (2048 >> level);
    const uint32_t most = GLTexturePages::mostLayers(large);
    REQUIRE(most > 1u);
    CHECK(most == PAGE_BYTES / chain);
    GLTexturePlace last;
    while (pages.layersOf(large) < 2 * most + 1) last = pages.allocate(large);
    CHECK(last.page->layers() == most);
    // A layer past PAGE_BYTES still goes up, a page of its own.
    GLTexturePages::Kind huge = large;
    huge.format = TextureInternalFormat::RGBA16F;
    huge.width  = 8192;
    huge.height = 8192;
    huge.levels = 14;
    CHECK(GLTexturePages::mostLayers(huge) == 1);
}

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

TEST("a chain built at upload is each level the mean of the area its texels lie over in the level above, at odd sides and one texel across too, in linear light where it holds color") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    // How much of texel @p at of a side of @p extent texels lies over texel @p above of the side of @p wide texels above it.
    const auto share = [](uint32_t at, uint32_t extent, uint32_t above, uint32_t wide) {
        const double texel = static_cast<double>(wide) / extent;
        return std::max(std::min((at + 1) * texel, above + 1.0) - std::max(at * texel, static_cast<double>(above)), 0.0) / texel;
    };
    for (const glm::uvec2 side : {glm::uvec2(8, 8), glm::uvec2(7, 5), glm::uvec2(5, 1), glm::uvec2(1, 6), glm::uvec2(1025, 1025)}) {
        for (const TextureInternalFormat format : {TextureInternalFormat::RGBA8, TextureInternalFormat::SRGBA8}) {
            const GLAssetTexture uploaded(pages, noise(format, side.x, side.y));
            const std::vector<std::vector<uint32_t>> held = levelsOf(uploaded.place());
            REQUIRE(held.size() == mipChainLength(side.x, side.y));
            const bool srgb = isSrgbFormat(format);
            std::array<double, 256> linear{};
            for (uint32_t byte = 0; byte < linear.size(); ++byte) {
                const double c = byte / 255.0;
                linear[byte] = !srgb ? c : c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            }
            const auto encoded = [&](double c) {
                const double e = !srgb ? c : c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
                return static_cast<uint32_t>(std::lround(e * 255.0));
            };
            // From the level above as it is held, a step either way for the store's rounding; alpha is linear.
            uint32_t worst = 0;
            for (uint32_t level = 1; level < held.size(); ++level) {
                const glm::uvec2 extent(mipExtent(side.x, level), mipExtent(side.y, level));
                const glm::uvec2 above(mipExtent(side.x, level - 1), mipExtent(side.y, level - 1));
                for (uint32_t y = 0; y < extent.y; ++y) for (uint32_t x = 0; x < extent.x; ++x) {
                    glm::dvec4 mean(0.0);
                    for (uint32_t v = 2 * y; v < std::min(2 * y + 3, above.y); ++v) for (uint32_t u = 2 * x; u < std::min(2 * x + 3, above.x); ++u) {
                        const uint32_t* texel = &held[level - 1][(v * above.x + u) * 4];
                        mean += share(x, extent.x, u, above.x) * share(y, extent.y, v, above.y) * glm::dvec4(linear[texel[0]], linear[texel[1]], linear[texel[2]], texel[3] / 255.0);
                    }
                    for (uint32_t c = 0; c < 4; ++c) {
                        const uint32_t wanted = c == 3 ? static_cast<uint32_t>(std::lround(mean.w * 255.0)) : encoded(mean[c]);
                        const uint32_t got    = held[level][(y * extent.x + x) * 4 + c];
                        worst = std::max(worst, got > wanted ? got - wanted : wanted - got);
                    }
                }
            }
            std::printf("  %ux%u: %u off at the most\n", side.x, side.y, worst);
            CHECK(worst <= 1u);
        }
    }
}

TEST("a texture holds what it was given, put up at once or in pieces, through memory that does not grow with it") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    Written written;
    written.watch(true);
    // The smallest first: every later one goes through the buffers it went through.
    const GLAssetTexture smallest(pages, solid({1, 2, 3, 255}));
    const uint64_t held = bufferBytes();
    REQUIRE(held > 0u);
    const auto rowHeight = [](TextureInternalFormat format) { return isCompressedFormat(format) ? 4u : 1u; };
    for (const TextureInternalFormat format : {TextureInternalFormat::RGBA8, TextureInternalFormat::BC7SRGBA}) {
        const TextureAsset wide = carried(format, 2048, 2048);
        REQUIRE(wide.pixelData.size() > 2 * BAND_BYTES);
        const GLAssetTexture whole(pages, wide);
        CHECK(pixelsOf(whole.place(), wide.params) == wide.pixelData);
        // Given all it may, a piece carries at most a band of a level's rows.
        GLAssetTexture coming(pages);
        coming.begin(wide);
        uint32_t pieces = 0;
        for (; !coming.written(); ++pieces) CHECK(coming.put(wide, UINT64_MAX) <= BAND_BYTES);
        uint32_t wanted = 0;
        for (uint32_t level = 0; level < wide.params.mipLevels; ++level) {
            const uint64_t band = BAND_BYTES / rowBytesOf(format, mipExtent(wide.params.width, level));
            const uint64_t rows = (mipExtent(wide.params.height, level) + rowHeight(format) - 1) / rowHeight(format);
            wanted += static_cast<uint32_t>((rows + band - 1) / band);
        }
        CHECK(pieces == wanted);
        CHECK(pixelsOf(coming.place(), wide.params) == wide.pixelData);
    }
    CHECK(bufferBytes() <= held);
    // The stream was made with the pages: no upload makes it.
    CHECK(written.made() == 0u);

    // Built, three channels stored as four at odd sides, and carried, of texels and of blocks.
    const std::array<TextureAsset, 5> textures = {
        noise(TextureInternalFormat::SRGBA8, 1024, 8),
        noise(TextureInternalFormat::RGB8, 1023, 7),
        carried(TextureInternalFormat::RGBA8, 1024, 8),
        carried(TextureInternalFormat::BC7SRGBA, 1022, 30),
        carried(TextureInternalFormat::BC4R, 2048, 32),
    };
    for (const TextureAsset& texture : textures) {
        const GLAssetTexture whole(pages, texture);
        GLAssetTexture coming(pages);
        coming.begin(texture);
        REQUIRE(coming.least() == GLAssetTexture::leastOf(texture));
        uint32_t pieces = 0;
        for (; !coming.written(); ++pieces) {
            const uint64_t least = coming.least();
            CHECK(coming.put(texture, least) == least);
        }
        // A piece a row of every level, carried or built.
        const uint32_t high = rowHeight(texture.params.internalFormat);
        uint32_t wanted     = 0;
        for (uint32_t level = 0; level < GLTexturePages::kindOf(texture.params).levels; ++level) wanted += (mipExtent(texture.params.height, level) + high - 1) / high;
        CHECK(pieces == wanted);
        CHECK(coming.least() == 0u);
        CHECK(coming.put(texture, UINT64_MAX) == 0u);
        CHECK(pixelsOf(coming.place(), texture.params) == texture.pixelData);
        CHECK(apart(coming.place(), whole.place()) == "");
    }
}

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

TEST("a region of a texture written again changes its texels there alone, and every texel of each level built below them that the region reaches") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    struct Case { uint32_t width, height; GridRegion region; };
    std::vector<Case> cases = {{16, 16, {5, 6, 9, 8}}, {13, 11, {0, 7, 3, 10}}, {1025, 1025, {511, 1024, 514, 1024}}, {1025, 1025, {3, 2, 1020, 1019}}};
    // Every texel alone, of odd sides, even ones and one texel across.
    for (const glm::ivec2 side : {glm::ivec2(9, 7), glm::ivec2(6, 8), glm::ivec2(5, 1)}) {
        for (int i = 0; i < side.x * side.y; ++i) {
            cases.push_back({static_cast<uint32_t>(side.x), static_cast<uint32_t>(side.y), {i % side.x, i / side.x, i % side.x, i / side.x}});
        }
    }
    for (const Case& each : cases) {
        const TextureAsset before = noise(TextureInternalFormat::SRGBA8, each.width, each.height);
        TextureAsset after = noise(TextureInternalFormat::SRGBA8, each.width, each.height, 77);
        TextureAsset said  = before;
        for (int j = each.region.j0; j <= each.region.j1; ++j) {
            for (int i = each.region.i0; i <= each.region.i1; ++i) {
                const size_t at = (static_cast<size_t>(j) * each.width + static_cast<size_t>(i)) * 4;
                std::copy_n(after.pixelData.begin() + static_cast<std::ptrdiff_t>(at), 4, said.pixelData.begin() + static_cast<std::ptrdiff_t>(at));
            }
        }
        GLAssetTexture written(pages, before);
        REQUIRE(written.canWriteRegion(after));
        const uint64_t upload = written.uploadId();
        // Its texels changed everywhere, and the region alone said: what was said is what moves.
        written.update(after, each.region);
        const GLAssetTexture whole(pages, said);
        CHECK(apart(written.place(), whole.place()) == "");
        CHECK(written.uploadId() != upload);
    }
    // One that carries its chain, or of a block format, takes none.
    const TextureAsset chain = carried(TextureInternalFormat::RGBA8, 4, 4);
    TextureAsset blocks = carried(TextureInternalFormat::BC7SRGBA, 4, 4);
    blocks.params.mipLevels = 1;
    blocks.pixelData.resize(textureLevelBytes(blocks.params, 0));
    for (const TextureAsset* none : {&chain, static_cast<const TextureAsset*>(&blocks)}) CHECK(!GLAssetTexture(pages, *none).canWriteRegion(*none));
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

TEST("a layered material is as fine as its finest map, and is drawn as it was until a map of another size is whole in it") {
    for (const bool seen : {false, true}) {
        Frames frames;
        ResourceManager& r = frames.resources;
        const TextureHandle still = r.add(redMap(40, 64), "test:still");
        const TextureHandle grown = r.add(redMap(90, 64), "test:grown");
        const MaterialHandle layered = layeredOf(r, {still, grown}, "test:ground");
        if (seen) frames.show(r.add(gridOf(2), "test:grid"), layered);
        frames.settle();
        const auto shows = [&](uint32_t first, uint32_t second) {
            const auto reds = layerReds(*frames.mirror, layered);
            return std::abs(static_cast<int>(reds[0]) - static_cast<int>(first)) <= 1
                && std::abs(static_cast<int>(reds[1]) - static_cast<int>(second)) <= 1;
        };
        const GLuint was = albedoArrayOf(*frames.mirror, layered);
        REQUIRE(was != 0);
        CHECK(shows(40, 90));
        changeTo(r, grown, redMap(200, 256));
        // One made, then each of its layers: the last puts it in the old one's place.
        for (uint32_t frame = 0; frame < MaterialAsset::MAX_LAYERS; ++frame) {
            frames.fills(1);
            CHECK(frames.mirror->deferred() == 1u);
            CHECK(albedoArrayOf(*frames.mirror, layered) == was);
            CHECK(shows(40, 90));
            CHECK(!frames.mirror->isComing(layered));
        }
        frames.fills(1);
        CHECK(frames.mirror->deferred() == 0u);
        CHECK(albedoArrayOf(*frames.mirror, layered) != was);
        CHECK(shows(40, 200));
        // Of the same size, it is filled where it lies.
        const GLuint held = albedoArrayOf(*frames.mirror, layered);
        changeTo(r, still, redMap(120, 64));
        frames.fills(1);
        CHECK(albedoArrayOf(*frames.mirror, layered) == held);
        CHECK(shows(120, 200));
        frames.letGo();
        CHECK(glIsTexture(was) == GL_FALSE);
        // However wide the largest is, no layer is read coarser than it was made.
        constexpr uint32_t WIDE = 4096;
        changeTo(r, still, noise(TextureInternalFormat::SRGBA8, WIDE, 4));
        frames.settle();
        const GLuint wide = albedoArrayOf(*frames.mirror, layered);
        GLint width  = 0;
        GLint height = 0;
        glGetTextureLevelParameteriv(wide, 0, GL_TEXTURE_WIDTH, &width);
        glGetTextureLevelParameteriv(wide, 0, GL_TEXTURE_HEIGHT, &height);
        CHECK(width == static_cast<GLint>(WIDE));
        CHECK(height == 256);
    }
}

TEST("the arrays hold a layer's occlusion in its color's alpha, one in glTF's map none, and a decal's shape there, with roughness and metallic beside the normal of either") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");
    using Texel = std::array<int, 4>;
    const auto mapOf = [](const Texel& texel) {
        constexpr uint32_t SIDE = 4;
        std::vector<uint8_t> texels;
        for (uint32_t i = 0; i < SIDE * SIDE; ++i) texels.insert(texels.end(), texel.begin(), texel.end());
        Vkm::OpenGL::Texture map("map", {GL_TEXTURE_2D_ARRAY, GL_RGBA8, SIDE, SIDE, 1, 1});
        map.upload(0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
        return map;
    };
    const Vkm::OpenGL::Texture albedo   = mapOf({255, 0, 255, 60});
    const Vkm::OpenGL::Texture normal   = mapOf({100, 150, 20, 30});
    const Vkm::OpenGL::Texture combined = mapOf({200, 40, 90, 10});
    GLLayerMaps::Layers layers(2);
    for (GLLayerMaps::Layer& layer : layers) {
        layer.albedo  = {{&albedo, 0}, 1};
        layer.normal  = {{&normal, 0}, 2};
        layer.surface = {{&combined, 0}, 3};
    }
    layers[1].gltfSurface = true;

    struct Case {
        GLLayerMaps::Use   use;
        uint32_t           color;    ///< The unit its color array is read on.
        uint32_t           surface;  ///< Its surface array's.
        std::array<int, 2> alphas;   ///< The color's alpha in each layer.
    };
    const Case CASES[] = {
        {GLLayerMaps::Use::Layers, GLBindings::LayerTextureSlots::COLOR, GLBindings::LayerTextureSlots::SURFACE, {200, 255}},
        {GLLayerMaps::Use::Decals, GLBindings::DecalTextureSlots::COLOR, GLBindings::DecalTextureSlots::SURFACE, {60, 60}},
    };
    for (const Case& each : CASES) {
        GLSpentTextures spent;
        GLLayerMaps     maps(each.use);
        maps.build(layers, copy, 1.0f, spent);
        maps.bind(maps);
        const auto apart = [](uint32_t unit, uint32_t layer, const Texel& meant) {
            glActiveTexture(GL_TEXTURE0 + unit);
            GLint array = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array);
            std::array<uint8_t, 4> held{};
            glGetTextureSubImage(static_cast<GLuint>(array), 0, 0, 0, static_cast<GLint>(layer), 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(held), held.data());
            int most = 0;
            for (size_t channel = 0; channel < held.size(); ++channel) most = std::max(most, std::abs(int{held[channel]} - meant[channel]));
            return most;
        };
        for (uint32_t layer = 0; layer < layers.size(); ++layer) {
            CHECK(apart(each.color, layer, {255, 0, 255, each.alphas[layer]}) <= 1);
            CHECK(apart(each.surface, layer, {100, 150, 40, 90}) <= 1);
        }
    }
}

TEST("the decal arrays take a power of two of layers, each halved till it fits a texture page, which is said once") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");

    // A map so large that eight layers of it fit a page and nine, which take sixteen, do not. It serves as the engine's combined map too: roughness in green, metallic in blue.
    constexpr uint32_t SIDE = 1024;
    std::vector<uint8_t> texels(size_t{SIDE} * SIDE * 4);
    for (size_t i = 0; i < texels.size(); i += 4) {
        texels[i]     = 200;
        texels[i + 1] = 40;
        texels[i + 2] = 90;
        texels[i + 3] = 255;
    }
    Vkm::OpenGL::Texture map("map", {GL_TEXTURE_2D_ARRAY, GL_RGBA8, SIDE, SIDE, 1, 1});
    map.upload(0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    const auto sampled = [](uint32_t unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        GLint name = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &name);
        return static_cast<GLuint>(name);
    };

    for (const uint32_t count : {8u, 9u}) {
        GLLayerMaps::Layers layers(count);
        for (GLLayerMaps::Layer& layer : layers) {
            layer.albedo  = {{&map, 0}, 1};
            layer.surface = {{&map, 0}, 1};
        }
        GLSpentTextures spent;
        GLLayerMaps     maps(GLLayerMaps::Use::Decals);
        maps.build(layers, copy, 1.0f, spent);
        maps.bind(maps);
        const GLuint color = sampled(GLBindings::DecalTextureSlots::COLOR);
        GLint width = 0;
        GLint depth = 0;
        glGetTextureLevelParameteriv(color, 0, GL_TEXTURE_WIDTH, &width);
        glGetTextureLevelParameteriv(color, 0, GL_TEXTURE_DEPTH, &depth);
        std::printf("  %u layers: %d texels a side, %d layers\n", count, width, depth);
        CHECK(depth == (count == 8u ? 8 : 16));
        CHECK(width == static_cast<GLint>(count == 8u ? SIDE : SIDE / 2));
        CHECK(countInLog("decal materials share one size") == (count == 8u ? 0 : 1));

        // No normal map: a flat normal, with the map's roughness and metallic beside it.
        std::array<uint8_t, 4> held{};
        glGetTextureSubImage(sampled(GLBindings::DecalTextureSlots::SURFACE), 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(held), held.data());
        const std::array<int, 4> meant = {128, 128, 40, 90};
        for (size_t channel = 0; channel < meant.size(); ++channel) CHECK(std::abs(int{held[channel]} - meant[channel]) <= 1);
    }
}

TEST("a layered material draws opaque whatever its type says") {
    const auto drawn = [](MaterialType type) {
        Screen screen;
        Scene& scene = screen.scene();
        ResourceManager& r = screen.resources();
        const Shapes shapes(r);
        addSun(scene);
        addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 0.0f, 0.0f});
        addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
        // By its own type and opacity, below the cutoff, it would be cut away or seen through.
        MaterialAsset blended;
        blended.type         = type;
        blended.albedo.w     = 0.3f;
        blended.layers[0]    = material(r, "test:red", {0.8f, 0.05f, 0.05f});
        blended.layerWeights = texture(r, "test:weights", 4, TextureUsage::Data, [](uint32_t, uint32_t) { return glm::vec4(1.0f, 0.0f, 0.0f, 0.0f); });
        place(scene, shapes.cube, r.add(std::move(blended), "test:blended"), {0.0f, 0.5f, 0.0f});
        return screen.shot();
    };
    const Picture opaque = drawn(MaterialType::Opaque);
    const glm::vec3 seen = opaque.mean(Rect::around({opaque.width / 2, opaque.height / 2}, 10));
    REQUIRE(seen.x > 2.0f * seen.y);
    for (const MaterialType type : {MaterialType::AlphaMask, MaterialType::Transparent, MaterialType::Unlit}) {
        const float apart = differing(opaque, drawn(type));
        std::printf("  type %d: %.4f of the frame apart\n", static_cast<int>(type), apart);
        CHECK(apart == 0.0f);
    }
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

    TextureAsset wide  = noise(TextureInternalFormat::RGBA8, 2 * MAX_TEXTURE_EDGE, 2);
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
