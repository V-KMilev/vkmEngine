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

Vkm::OpenGL::Texture grayMap(uint32_t side, uint8_t gray) {
    const std::vector<uint8_t> texels(size_t{side} * side * 4, gray);
    Vkm::OpenGL::Texture map("map", {GL_TEXTURE_2D_ARRAY, GL_SRGB8_ALPHA8, side, side, 1, 1});
    map.upload(0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
    return map;
}

GLuint albedoArray(const GLLayerMaps& maps) {
    maps.bind(maps);
    glActiveTexture(GL_TEXTURE0 + GLBindings::LayerTextureSlots::COLOR);
    GLint array = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array);
    return static_cast<GLuint>(array);
}

std::array<int, MaterialAsset::MAX_LAYERS> layerReds(const GLLayerMaps& maps) {
    const GLuint array = albedoArray(maps);
    std::array<int, MaterialAsset::MAX_LAYERS> reds{};
    for (size_t layer = 0; layer < reds.size(); ++layer) {
        std::array<uint8_t, 4> texel{};
        glGetTextureSubImage(array, 0, 0, 0, static_cast<GLint>(layer), 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(texel), texel.data());
        reds[layer] = texel[0];
    }
    return reds;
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

// A stream places one as it turns.
class Fences {
    public:
        Fences() { s_place = std::exchange(glad_glFenceSync, place); }
        ~Fences() { glad_glFenceSync = s_place; }

        Fences(const Fences& other) = delete;
        Fences& operator=(const Fences& other) = delete;

        Fences(Fences && other) = delete;
        Fences& operator=(Fences && other) = delete;

    public:
        uint32_t placed() const { return s_placed; }
        void clear() { s_placed = 0; }

    private:
        static GLsync GLAPIENTRY place(GLenum condition, GLbitfield flags) {
            ++s_placed;
            return s_place(condition, flags);
        }

    private:
        inline static PFNGLFENCESYNCPROC s_place  = nullptr;
        inline static uint32_t           s_placed = 0;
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
        lane.add(spent, 0, "Spent");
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
        run(spent, LIMIT);
        std::vector<uint8_t> meters;
        FrameJob& job = mirror->uploadsJob();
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
        run(spent, LIMIT);
        run(mirror->uploadsJob(), LIMIT);
        run(mirror->fillsJob(), count);
        end();
    }

    static void run(FrameJob& job, uint32_t count) {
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

    template<typename Asset>
    uint32_t piecesUntilUp(const Handle<Asset>& handle) {
        uint32_t frames = 0;
        while (!isUp(handle) && frames < LIMIT) {
            pieces(1);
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

TEST("a kind's textures share pages, each new page holding as many layers as the kind's pages before it, and none moves as the kind grows") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(solid({0, 0, 0, 255}).params);
    constexpr uint32_t COUNT = 40;
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    std::vector<GLTexturePlace>                  placed;
    for (uint32_t i = 0; i < COUNT; ++i) {
        held.push_back(std::make_unique<GLAssetTexture>(pages, solid({static_cast<uint8_t>(i), 0, 0, 255})));
        placed.push_back(held.back()->place());
        // The power of two at or past the textures held.
        uint32_t doubled = 1;
        while (doubled < i + 1) doubled *= 2;
        CHECK(pages.layersOf(kind) == doubled);
    }
    // Pages of 1, 1, 2, 4 ... 32 layers: one, and one for each doubling past it.
    CHECK(pages.pageCount() == 7);
    for (uint32_t i = 0; i < COUNT; ++i) {
        CHECK(held[i]->place() == placed[i]);
        CHECK(redAt(placed[i]) == i);
    }
}

TEST("a kind's pages stop doubling at the layers an array is promised, and at what a page may hold") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLTexturePages::Kind small = GLTexturePages::kindOf(solid({0, 0, 0, 255}).params);
    CHECK(GLTexturePages::mostLayers(small) == GLTexturePages::MOST_LAYERS);
    // Taken unfilled: 1, 1, 2 ... MOST_LAYERS / 2 hold MOST_LAYERS, then a page holds MOST_LAYERS, and the one after it no more.
    std::vector<GLTexturePlace> taken;
    for (uint32_t i = 0; i < 2 * GLTexturePages::MOST_LAYERS + 1; ++i) taken.push_back(pages.allocate(small));
    CHECK(pages.layersOf(small) == 3 * GLTexturePages::MOST_LAYERS);
    CHECK(taken.back().page->layers() == GLTexturePages::MOST_LAYERS);
    for (const GLTexturePlace& place : taken) pages.release(place);
    letGo(pages);
    CHECK(pages.pageCount() == 0);

    // A 2048 texel RGBA8 chain: as many as PAGE_BYTES holds whole, and pages of them that stop doubling there.
    GLTexturePages::Kind large = small;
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

TEST("a texture let go of gives its layer back once no frame in flight draws it, the next of its kind takes it, and a page holding none goes while its kind is not past FILL_MARK without it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    for (uint8_t i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, solid({i, 0, 0, 255})));
    // Pages of 1, 1 and 2 layers, the last two textures sharing the third.
    REQUIRE(pages.pageCount() == 3);
    REQUIRE(held[2]->place().page == held[3]->place().page);
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(solid({0, 0, 0, 255}).params);
    const GLTexturePlace freed = held[2]->place();
    held[2].reset();
    // Held while the frame that let it go may be in flight.
    for (uint32_t frame = 0; frame < Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT; ++frame) {
        pages.endFrame();
        CHECK(pages.grows(kind));
    }
    pages.endFrame();
    CHECK(!pages.grows(kind));
    const GLAssetTexture taker(pages, solid({99, 0, 0, 255}));
    CHECK(taker.place() == freed);
    CHECK(redAt(freed) == 99);
    CHECK(redAt(held[3]->place()) == 3);
    // With one of the third page's gone too, the kind is not past FILL_MARK without the second page, so that page goes once free; the others stay.
    const GLTexturePlace first = held[0]->place();
    held[3].reset();
    held[1].reset();
    CHECK(pages.pageCount() == 3);
    letGo(pages);
    CHECK(pages.pageCount() == 2);
    CHECK(held[0]->place() == first);
    CHECK(redAt(first) == 0);
}

TEST("a texture made again at another size moves to that size's pages, giving its layer back, and at its own it stays") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    GLAssetTexture moved(pages, solid({10, 0, 0, 255}));
    const GLTexturePages::Kind small = GLTexturePages::kindOf(solid({0, 0, 0, 255}).params);
    moved.update(solid({20, 0, 0, 255}, 8));
    letGo(pages);
    CHECK(pages.layersOf(small) == 0);
    CHECK(pages.pageCount() == 1);
    CHECK(moved.place().page->width() == 8);
    CHECK(redAt(moved.place()) == 20);
    const GLTexturePlace there = moved.place();
    moved.update(solid({30, 0, 0, 255}, 8));
    CHECK(moved.place() == there);
    CHECK(redAt(there) == 30);
}

TEST("an upload makes a page where its kind has no layer free, and not where its texture keeps its layer") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const TextureAsset small = solid({1, 0, 0, 255});
    const TextureAsset large = solid({1, 0, 0, 255}, 8);
    CHECK(GLAssetTexture::makesPage(pages, nullptr, small));
    // Pages of 1, 1 and 2 layers: the first two full, the third with one free.
    const GLAssetTexture first(pages, small);
    CHECK(GLAssetTexture::makesPage(pages, nullptr, small));
    const GLAssetTexture second(pages, small);
    CHECK(GLAssetTexture::makesPage(pages, nullptr, small));
    const GLAssetTexture third(pages, small);
    CHECK(!GLAssetTexture::makesPage(pages, nullptr, small));
    // Made again at its own kind it keeps its layer; at another, which has no page yet, it makes one.
    CHECK(!GLAssetTexture::makesPage(pages, &first, small));
    CHECK(GLAssetTexture::makesPage(pages, &first, large));
}

TEST("a kind's layers taken past FILL_MARK have its next page made ahead of need, and a page left empty stays while the kind would be past it without it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const TextureAsset small = solid({1, 0, 0, 255});
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(small.params);
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    // A kind of one layer is not grown ahead; its second texture makes a page, and the next page, as large as the kind, is due.
    held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    CHECK(!pages.crowded());
    held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    REQUIRE(pages.crowded());
    CHECK(*pages.crowded() == kind);
    CHECK(pages.pageBytes(kind) == 2 * GLTexturePages::layerBytes(kind));
    pages.grow(kind);
    CHECK(!pages.crowded());
    CHECK(pages.pageCount() == 3u);
    CHECK(!GLAssetTexture::makesPage(pages, nullptr, small));
    // Pages of 1, 1 and 2 layers, all four taken: past the mark again.
    for (int i = 0; i < 2; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    REQUIRE(pages.pageCount() == 3u);
    CHECK(pages.crowded());
    // The second let go of: its page stays, as the kind is past the mark without it; the first then: its page goes.
    held[1].reset();
    letGo(pages);
    CHECK(pages.pageCount() == 3u);
    held[0].reset();
    letGo(pages);
    CHECK(pages.pageCount() == 2u);
    // A kind whose page holds one layer alone, past half what a page may hold, is made for what takes it, never ahead.
    GLTexturePages::Kind huge = kind;
    huge.width  = 2900;
    huge.height = 2900;
    huge.levels = 1;
    REQUIRE(GLTexturePages::mostLayers(huge) == 1u);
    const GLTexturePlace one = pages.allocate(huge);
    const GLTexturePlace two = pages.allocate(huge);
    CHECK(!pages.crowded());
    pages.release(two);
    pages.release(one);
}

TEST("with a kind's last texture go all its pages, the one made ahead of need too, which stays while a texture of the kind is held") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLAssetTexture other(pages, solid({1, 0, 0, 255}, 8));
    const TextureAsset small = solid({1, 0, 0, 255});
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(small.params);
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    for (int i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    // Pages of 1, 1 and 2 layers, all taken: the next, of 4, is made ahead.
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

TEST("what goes up at once holds what it was given, however many bands it is, through memory made with the pages that does not grow with it") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    Written written;
    written.watch(true);
    // The smallest first: every later one goes through the buffers it went through.
    const GLAssetTexture least(pages, solid({1, 2, 3, 255}));
    const uint64_t held = bufferBytes();
    REQUIRE(held > 0u);
    for (const uint32_t side : {1024u, 2048u}) {
        for (const TextureInternalFormat format : {TextureInternalFormat::RGBA8, TextureInternalFormat::BC7SRGBA}) {
            const TextureAsset texture = carried(format, side, side);
            if (side == 2048u) REQUIRE(texture.pixelData.size() > 2 * BAND_BYTES);
            const GLAssetTexture whole(pages, texture);
            CHECK(pixelsOf(whole.place(), texture.params) == texture.pixelData);
        }
    }
    CHECK(bufferBytes() <= held);
    // The stream was made with the pages: no upload makes it.
    CHECK(written.made() == 0u);
}

TEST("a frame's stream holds one write of all its region, and not two of as many bytes, as the second may be padded") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    // The pages wrote to it as they were made: the next region is empty.
    pages.endFrame();
    constexpr uint64_t REGION = uint64_t{REGION_BANDS} * BAND_BYTES;
    CHECK(pages.fits(REGION, 1));
    CHECK(!pages.fits(REGION, 2));
}

TEST("a texture put up in pieces holds what one put up whole does, its least piece a row of texels or of blocks, carried or built, and its most a band") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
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
        const uint32_t high = isCompressedFormat(texture.params.internalFormat) ? 4 : 1;
        uint32_t wanted     = 0;
        for (uint32_t level = 0; level < GLTexturePages::kindOf(texture.params).levels; ++level) wanted += (mipExtent(texture.params.height, level) + high - 1) / high;
        CHECK(pieces == wanted);
        CHECK(coming.least() == 0u);
        CHECK(coming.put(texture, UINT64_MAX) == 0u);
        CHECK(pixelsOf(coming.place(), texture.params) == texture.pixelData);
        CHECK(apart(coming.place(), whole.place()) == "");
    }
    // Given all it may, a piece carries at most a band of a level's rows.
    const TextureAsset wide = carried(TextureInternalFormat::RGBA8, 2048, 2048);
    REQUIRE(wide.pixelData.size() > 2 * BAND_BYTES);
    GLAssetTexture coming(pages);
    coming.begin(wide);
    uint32_t pieces = 0;
    for (; !coming.written(); ++pieces) CHECK(coming.put(wide, UINT64_MAX) <= BAND_BYTES);
    // As many rows as a band holds a piece, a level at a time.
    uint32_t wanted = 0;
    for (uint32_t level = 0; level < wide.params.mipLevels; ++level) {
        const uint64_t band = BAND_BYTES / rowBytesOf(wide.params.internalFormat, mipExtent(wide.params.width, level));
        wanted += static_cast<uint32_t>((mipExtent(wide.params.height, level) + band - 1) / band);
    }
    CHECK(pieces == wanted);
    CHECK(pixelsOf(coming.place(), wide.params) == wide.pixelData);
}

TEST("a mesh put up in pieces holds what one put up whole does, and the same surface in its lightmap") {
    const Device device;
    MeshAsset skinned = gridOf(40);
    skinned.lightmapUVs.clear();
    for (uint32_t i = 0; i < skinned.vertices.size(); ++i) skinned.skin.push_back({{static_cast<uint16_t>(i % 7), 1, 0, 0}, {200, 55, 0, 0}});
    for (const MeshAsset& mesh : {gridOf(40), skinned}) {
        GLMeshPool pool;
        const auto held = [&](const GLMesh& put) { return drawnOf(put, mesh.vertices.size()); };
        const GLMesh whole(pool, mesh);
        GLMesh coming(pool);
        coming.begin(mesh);
        REQUIRE(coming.least() == GLMeshPool::vertexBytes(GLMeshPool::layoutOf(mesh)));
        int pieces   = 0;
        uint64_t put = 0;
        // Each piece no more than it was given, and no less than its least.
        constexpr uint64_t MOST = 600;
        for (; !coming.written(); ++pieces) {
            const uint64_t least = coming.least();
            const uint64_t done  = coming.put(mesh, MOST);
            CHECK(done <= std::max(MOST, least));
            CHECK(done >= least);
            put += done;
        }
        CHECK(pieces > 10);
        CHECK(put == GLMeshPool::bytesOf(mesh));
        CHECK(coming.least() == 0u);
        CHECK(held(coming) == held(whole));
        CHECK(coming.lightmapped() == whole.lightmapped());
        CHECK(whole.lightmapped() == !mesh.lightmapUVs.empty());
        CHECK(glm::all(glm::epsilonEqual(coming.lightmapArea(), whole.lightmapArea(), 1e-3f)));
    }
}

TEST("a mesh goes into the mesh pool from the CPU, a band at a time, its page laid out as it is made, and a draw of it reads its bytes") {
    const Device device;
    const double bands = 8.0 * BAND_BYTES;
    const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(bands / sizeof(Vertex))));
    const MeshAsset large = gridOf(side);
    MeshAsset bare = gridOf(8);
    bare.lightmapUVs.clear();
    MeshAsset skinned = gridOf(40);
    skinned.lightmapUVs.clear();
    for (uint32_t i = 0; i < skinned.vertices.size(); ++i) skinned.skin.push_back({{static_cast<uint16_t>(i % 7), 1, 0, 0}, {200, 55, 0, 0}});

    GLMeshPool pool;
    Written written;
    // Puts @p mesh up whole, or a band at a time as the mirror does ahead of need, and checks what went in and how.
    const auto check = [&](const MeshAsset& mesh, bool pieces) {
        auto put = std::make_unique<GLMesh>(pool);
        // A page it makes is three buffers, laid out as it is made by a word into each.
        const bool     makes = pool.makesPage(mesh);
        const uint64_t laid  = makes ? 3 * sizeof(uint32_t) : 0;
        written.watch(true);
        put->begin(mesh);
        if (pieces) {
            while (!put->written()) put->put(mesh, BAND_BYTES);
        } else {
            put->put(mesh, UINT64_MAX);
        }
        const uint64_t fromCpu = written.fromCpu();
        const uint64_t copied  = written.copied();
        const uint64_t largest = written.largest();
        const uint32_t made    = written.made();
        written.watch(false);

        const std::vector<uint8_t> beside = mesh.skin.empty()
            ? (mesh.lightmapUVs.empty() ? std::vector<uint8_t>(mesh.vertices.size() * sizeof(glm::vec2), 0) : bytesOf(mesh.lightmapUVs))
            : bytesOf(mesh.skin);
        const uint64_t bytes = mesh.vertices.size() * sizeof(Vertex) + beside.size() + mesh.indices.size() * sizeof(uint32_t);
        std::printf("  %zu vertices %s: %llu bytes written, the largest %llu, %u buffers made\n", mesh.vertices.size(), pieces ? "in pieces" : "whole",
                    static_cast<unsigned long long>(fromCpu), static_cast<unsigned long long>(largest), made);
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
    const auto whole  = check(large, false);
    const auto pieced = check(large, true);
    // One with no lightmap coordinates where one with them was, once its space is free, its page kept by another: zeros beside its vertices.
    auto lit = check(gridOf(8), false);
    const auto keeper = check(gridOf(2), false);
    const uint32_t litPage = lit->page();
    const int32_t litAt = lit->command(1, 0).baseVertex;
    lit.reset();
    letGo(pool);
    const auto zeros = check(bare, false);
    CHECK(zeros->page() == litPage);
    CHECK(zeros->command(1, 0).baseVertex == litAt);
    const auto posed = check(skinned, true);
}

TEST("a mesh pool whose layout's meshes fill its pages past FILL_MARK has that layout's next page made ahead of need, and a page left empty stays while the rest would be past it without it") {
    const Device device;
    GLMeshPool pool;
    // A page made with the pool for each layout: no mesh makes the first.
    const MeshAsset grid = gridOf(100);
    REQUIRE(!pool.makesPage(grid));
    REQUIRE(4 * grid.indices.size() < GLMeshPool::FIRST_INDICES);
    // Its indices put the first page past the mark at the fourth: the next is due, and the fifth would make it.
    std::vector<std::unique_ptr<GLMesh>> first;
    for (int i = 0; i < 3; ++i) {
        first.push_back(std::make_unique<GLMesh>(pool, grid));
        CHECK(!pool.crowded());
    }
    first.push_back(std::make_unique<GLMesh>(pool, grid));
    REQUIRE(pool.crowded());
    CHECK(*pool.crowded() == VertexLayout::Static);
    CHECK(pool.makesPage(grid));
    CHECK(pool.pageBytes(VertexLayout::Static) > 0u);
    pool.grow(VertexLayout::Static);
    CHECK(!pool.crowded());
    CHECK(!pool.makesPage(grid));
    // The one mesh of that page let go of, the first past the mark without it: the page stays.
    auto second = std::make_unique<GLMesh>(pool, grid);
    CHECK(second->page() != first.front()->page());
    const uint64_t held = bufferBytes();
    second.reset();
    letGo(pool);
    CHECK(bufferBytes() == held);
    CHECK(!pool.makesPage(grid));
    // Two of the first let go of, the first is not past it without the other: that page goes with its last mesh, once no frame in flight draws it.
    second = std::make_unique<GLMesh>(pool, grid);
    first.pop_back();
    first.pop_back();
    second.reset();
    CHECK(bufferBytes() == held);
    letGo(pool);
    CHECK(bufferBytes() < held);
}

TEST("with a layout's last mesh go all its pages, the one made ahead of need too") {
    const Device device;
    GLMeshPool pool;
    // The layout has the one page made with the pool, and the next would be as big.
    const uint64_t without = bufferBytes() - pool.pageBytes(VertexLayout::Static);
    std::vector<std::unique_ptr<GLMesh>> held;
    for (int i = 0; i < 4; ++i) held.push_back(std::make_unique<GLMesh>(pool, gridOf(100)));
    REQUIRE(pool.crowded());
    pool.grow(*pool.crowded());
    held.clear();
    letGo(pool);
    CHECK(bufferBytes() == without);
}

TEST("a mesh alone in its layout put up whole again keeps its page, makes none, and writes no space a frame in flight may draw, which is free again once none does") {
    const Device device;
    MeshAsset skinned = gridOf(40);
    skinned.lightmapUVs.clear();
    for (uint32_t i = 0; i < skinned.vertices.size(); ++i) skinned.skin.push_back({{static_cast<uint16_t>(i % 7), 1, 0, 0}, {200, 55, 0, 0}});
    GLMeshPool pool;
    GLMesh posed(pool, skinned);
    const uint32_t page = posed.page();
    std::vector<int32_t> placed = {posed.command(1, 0).baseVertex};
    Written written;
    written.watch(true);
    // Put up again whole a frame at a time, as one made every frame is: each time where no frame in flight may draw it.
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

TEST("the mesh pool puts a mesh in the first free space it fits, and space given back joins its neighbors' once no frame in flight draws it") {
    const Device device;
    GLMeshPool pool;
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
}

TEST("a mesh with no triangles is drawn as nothing in a multi-draw though the first page of the mesh pool has gone") {
    const Device device;
    GLMeshPool pool;
    // The first page's one mesh let go of: the page goes, its layout not crowded without it.
    const uint64_t held = bufferBytes();
    pool.remove(pool.reserve(meshOf(30)));
    letGo(pool);
    REQUIRE(bufferBytes() < held);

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

TEST("a full mesh pool grows by a page as big as its layout's pages together, every mesh kept where it is, and a page left empty goes unless the rest would be past FILL_MARK without it") {
    const Device device;
    GLMeshPool pool;
    constexpr uint32_t FIRST = GLMeshPool::FIRST_VERTICES;
    // meshOf has as many indices as vertices, and a page holds more indices, so the vertices fill it.
    static_assert(GLMeshPool::FIRST_INDICES >= FIRST);
    const MeshRange whole = pool.reserve(meshOf(FIRST));

    // The first page full: a second as big, the first's mesh where it was.
    const MeshRange second = pool.reserve(meshOf(1));
    CHECK(second.page != whole.page);
    CHECK(second.firstVertex == 0u);
    const MeshRange rest = pool.reserve(meshOf(FIRST - 1));
    CHECK(rest.page == second.page);
    CHECK(rest.firstVertex == 1u);

    // Both full: a third as big as the two.
    const MeshRange third = pool.reserve(meshOf(1));
    CHECK(third.page != whole.page);
    CHECK(third.page != second.page);
    CHECK(pool.reserve(meshOf(2 * FIRST - 1)).page == third.page);

    // The emptied second page stays, as the others would be past FILL_MARK without it.
    pool.remove(second);
    pool.remove(rest);
    letGo(pool);
    const MeshRange kept = pool.reserve(meshOf(FIRST));
    CHECK(kept.page == second.page);

    // Emptied again with the first page's mesh gone too, the others are not past FILL_MARK: it goes, and the next page made, as big as the two left, takes its place.
    pool.remove(whole);
    pool.remove(kept);
    letGo(pool);
    const MeshRange next = pool.reserve(meshOf(3 * FIRST));
    CHECK(next.page == second.page);
    CHECK(next.vertexCount == 3 * FIRST);

    // A skinned mesh takes a page of its layout.
    MeshAsset skinned = meshOf(3);
    skinned.skin.resize(3);
    const MeshRange posed = pool.reserve(skinned);
    CHECK(posed.layout == VertexLayout::Skinned);
    CHECK(posed.indexCount == 3u);
    CHECK(posed.page != whole.page);
    CHECK(posed.page != third.page);
    CHECK(posed.page != next.page);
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

TEST("a region written again narrower than its rows, as a brush's dab is, makes no more allocations than whole rows do") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const TextureAsset map = noise(TextureInternalFormat::RGBA8, 256, 256);
    GLAssetTexture written(pages, map);
    REQUIRE(written.canWriteRegion(map));
    // The allocations of four writes of @p region after the first, which makes what the rest reuse.
    const auto made = [&](const GridRegion& region) {
        written.update(map, region);
        const uint64_t before = allocations();
        for (int i = 0; i < 4; ++i) written.update(map, region);
        return allocations() - before;
    };
    // A square, and the whole rows it lies in: each reaches every level built.
    CHECK(made(GridRegion{32, 32, 95, 95}) == made(GridRegion{0, 32, 255, 95}));
}

TEST("a texture past a band goes up ahead of need a piece at a time, drawn as before till the last, the rest at once once a draw needs it, and all of it anew where it changed since its pieces began") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureAsset large = noise(TextureInternalFormat::SRGBA8, 2048, 2048);
    REQUIRE(large.pixelData.size() > 2 * BAND_BYTES);
    // A piece a frame: nothing of it drawn till its last.
    const TextureHandle map = r.add(TextureAsset(large), "test:map");
    uint32_t taken = 0;
    for (; !frames.isUp(map) && taken < LIMIT; ++taken) {
        CHECK(!frames.mirror->getTexture(map));
        frames.pieces(1);
    }
    std::printf("  up in %u pieces\n", taken);
    REQUIRE(frames.isUp(map));
    CHECK(taken > 2u);
    // Another, two pieces up, then drawn.
    const TextureHandle drawn = r.add(TextureAsset(large), "test:drawn");
    frames.pieces(1);
    frames.pieces(1);
    CHECK(!frames.mirror->getTexture(drawn));
    MaterialAsset look;
    look.albedoTexture = drawn;
    const MeshHandle grid = r.add(gridOf(1), "test:grid");
    frames.show(grid, r.add(std::move(look), "test:look"));
    frames.pieces(0);
    REQUIRE(frames.isUp(drawn));
    CHECK(frames.mirror->deferred() == 0u);
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLAssetTexture whole(pages, large);
    CHECK(apart(frames.mirror->getTexture(drawn)->place(), whole.place()) == "");
    // Another, two pieces up, then changed and drawn in one frame: none of what went up of it before is kept.
    const TextureHandle changed = r.add(TextureAsset(large), "test:changed");
    frames.pieces(1);
    frames.pieces(1);
    REQUIRE(frames.mirror->deferred() == 1u);
    const TextureAsset other = noise(TextureInternalFormat::SRGBA8, 2048, 2048, 9);
    r.edit(changed).pixelData = other.pixelData;
    r.commit(changed);
    MaterialAsset seen;
    seen.albedoTexture = changed;
    frames.show(grid, r.add(std::move(seen), "test:seen"));
    frames.pieces(0);
    REQUIRE(frames.isUp(changed));
    const GLAssetTexture anew(pages, other);
    CHECK(apart(frames.mirror->getTexture(changed)->place(), anew.place()) == "");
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

TEST("what goes up ahead of need writes no more a frame through the mirror's streams than a region of each holds, a texture whole, in pieces or where it changed, and a material's block, so each turns at the frame's end alone, and all of it goes up") {
    Frames frames;
    ResourceManager& r = frames.resources;
    frames.settle();
    // Textures of a band each, three regions' worth, one past a region that goes up in pieces, and two regions' worth of materials' blocks.
    std::vector<TextureHandle> maps;
    for (uint32_t i = 0; i < 3 * REGION_BANDS; ++i) {
        maps.push_back(r.add(noise(TextureInternalFormat::SRGBA8, 512, 512, i + 1), "test:map" + std::to_string(i)));
        REQUIRE(r.get(maps.back()).pixelData.size() == BAND_BYTES);
    }
    const TextureHandle large = r.add(noise(TextureInternalFormat::SRGBA8, 2048, 2048), "test:large");
    REQUIRE(r.get(large).pixelData.size() > REGION_BANDS * BAND_BYTES);
    std::vector<MaterialHandle> looks;
    for (uint64_t i = 0; i <= 2 * BAND_BYTES / sizeof(MaterialUBO); ++i) looks.push_back(r.add(MaterialAsset{}, "test:look" + std::to_string(i)));
    const auto up = [&] {
        const auto isUp  = [&](const TextureHandle& map) { return frames.isUp(map); };
        const auto shown = [&](const MaterialHandle& look) { return frames.mirror->getMaterial(look) != nullptr; };
        return std::all_of(maps.begin(), maps.end(), isUp) && frames.isUp(large) && std::all_of(looks.begin(), looks.end(), shown);
    };
    Fences fences;
    const auto untilUp = [&] {
        for (uint32_t frame = 0; !up() && frame < LIMIT; ++frame) {
            frames.sync();
            fences.clear();
            frames.work.run(frames.lane);
            CHECK(fences.placed() == 0u);
            frames.end();
        }
        CHECK(up());
    };
    untilUp();
    // Each of a band changed whole, said: it goes up where it changed.
    for (const TextureHandle& map : maps) r.commit(map, GridRegion{0, 0, 511, 511});
    untilUp();
}

TEST("the mirror's streams are fenced at the end of a frame that wrote to them, each its own, and a frame that uploads nothing places no fence") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map = r.add(solid({200, 100, 50, 255}), "test:map");
    const MaterialHandle look = r.add(MaterialAsset{}, "test:look");
    frames.settle();
    Fences fences;
    const auto placed = [&] {
        fences.clear();
        frames.next();
        return fences.placed();
    };
    CHECK(placed() == 0u);
    r.commit(look);
    CHECK(placed() == 1u);
    CHECK(placed() == 0u);
    r.commit(map);
    CHECK(placed() == 1u);
    CHECK(placed() == 0u);
    r.commit(look);
    r.commit(map);
    CHECK(placed() == 2u);
    CHECK(placed() == 0u);
}

TEST("a mesh past a band goes up ahead of need a piece at a time, up at its version once its last piece is, and one made again while its pieces came goes up whole in one, the one before held till then") {
    Frames frames;
    ResourceManager& r    = frames.resources;
    const MeshAsset large = gridOf(300);
    REQUIRE(GLMeshPool::bytesOf(large) > 2 * BAND_BYTES);
    const MeshHandle grid = r.add(MeshAsset(large), "test:grid");
    const uint64_t was = r.get(grid).version();
    uint32_t taken = 0;
    for (; !frames.isUp(grid) && taken < LIMIT; ++taken) {
        CHECK(!frames.mirror->getMesh(grid));
        frames.pieces(1);
    }
    REQUIRE(frames.isUp(grid));
    CHECK(taken > 2u);
    // Made again: some pieces up, then made again once more, unlike it.
    MeshAsset again = gridOf(300);
    r.swapValue(grid, again);
    for (int frame = 0; frame < 3; ++frame) frames.pieces(1);
    CHECK(frames.mirror->isUploaded(grid, was));
    CHECK(!frames.isUp(grid));
    MeshAsset last = gridOf(300);
    for (Vertex& vertex : last.vertices) vertex.position.y += 1.0f;
    const MeshAsset wanted = last;
    r.swapValue(grid, last);
    // It keeps its turn, and its least piece is all of it, the first after the pool's pages.
    FrameJob& uploads = frames.mirror->uploadsJob();
    for (taken = 0; !frames.isUp(grid) && taken < 3; ++taken) {
        CHECK(frames.mirror->isUploaded(grid, was));
        frames.sync();
        CHECK(frames.mirror->deferred() == 1u);
        const std::optional<FrameJob::Piece> piece = uploads.next();
        REQUIRE(piece);
        uploads.run(piece->least);
        frames.end();
    }
    CHECK(frames.isUp(grid));
    CHECK(!frames.mirror->isUploaded(grid, was));
    // All of it the last made, none of the pieces that went up before.
    const std::array<std::vector<uint8_t>, 3> drawn = drawnOf(*frames.mirror->getMesh(grid), wanted.vertices.size());
    CHECK(drawn[0] == bytesOf(wanted.vertices));
    CHECK(drawn[1] == bytesOf(wanted.lightmapUVs));
    CHECK(drawn[2] == bytesOf(wanted.indices));
    // Once up, it goes up in pieces again as it changes next.
    r.commit(grid);
    CHECK(frames.piecesUntilUp(grid) > 2u);
}

TEST("a mesh added while the game plays goes up ahead of need with nothing drawing it, owed from the frame after the add until it is up") {
    Screen screen;
    yard(screen.scene(), screen.resources());

    // Grids no object draws, as a terrain's chunks are while it arrives, added once nothing covers the frame.
    constexpr uint32_t GRIDS = 24;
    std::vector<MeshHandle> grids;
    std::vector<uint32_t> owed;
    screen.play(UNDER_WAY + SLOWED, [&](int frame) {
        ResourceManager& r = screen.resources();
        if (!grids.empty()) {
            owed.push_back(screen.readiness().uploads);
            if (owed.back() == 0) screen.finish();
        } else if (frame >= UNDER_WAY && !screen.game().engine().sceneChange().covered()) {
            for (uint32_t i = 0; i < GRIDS; ++i) {
                grids.push_back(r.add(flatGridOf(32), "test:grid" + std::to_string(i)));
            }
        }
    }, 16);

    // Owed the frame after the add, never more as they go up, none left at the end. Two frames at the least, more where they cost more than a frame's share.
    REQUIRE(owed.size() >= 2u);
    CHECK(owed[0] > 0u);
    for (size_t i = 1; i < owed.size(); ++i) CHECK(owed[i] <= owed[i - 1]);
    CHECK(owed.back() == 0u);
    for (const MeshHandle& grid : grids) CHECK(screen.backend().isUploaded(grid, screen.resources().get(grid).version()));
}

TEST("a mesh added while the game plays goes up ahead of need, and what is left of it at once once an object draws it") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());

    // Grids of several bands each, added once nothing covers the frame; the second is drawn on the floor the frame after its add.
    constexpr uint32_t SQUARES = 300;
    MeshHandle first;
    MeshHandle second;
    std::vector<uint32_t> owed;
    uint32_t owedOnceDrawn = 1;
    int drawnAt = -1;
    screen.play(UNDER_WAY + 40, [&](int frame) {
        ResourceManager& r = screen.resources();
        if (drawnAt >= 0) {
            if (frame == drawnAt + 1) owedOnceDrawn = screen.readiness().uploads;
        } else if (second) {
            const MaterialHandle look = material(r, "test:green", {0.1f, 0.8f, 0.1f});
            place(scene, second, look, {-1.0f, 0.05f, 1.0f}, glm::vec3(2.0f / SQUARES));
            drawnAt = frame;
        } else if (first && owed.size() > 1 && owed.back() == 0) {
            MeshAsset grid = flatGridOf(SQUARES);
            grid.computeAndSetBounds();
            second = r.add(std::move(grid), "test:drawn");
        } else if (first) {
            owed.push_back(screen.readiness().uploads);
        } else if (frame >= UNDER_WAY && !screen.game().engine().sceneChange().covered()) {
            first = r.add(flatGridOf(SQUARES), "test:grid");
        }
    }, 16);

    // Owed while it goes up, then up; the second up whole the frame it is drawn.
    REQUIRE(GLMeshPool::bytesOf(screen.resources().get(first)) > 2 * BAND_BYTES);
    REQUIRE(drawnAt >= 0);
    CHECK(owed.front() > 0u);
    CHECK(screen.backend().isUploaded(first, screen.resources().get(first).version()));
    CHECK(owedOnceDrawn == 0u);
    CHECK(screen.backend().isUploaded(second, screen.resources().get(second).version()));
}

TEST("a mesh or a texture removed while its pieces go up gives back all it took") {
    Frames frames;
    ResourceManager& r = frames.resources;
    // Holds the page that the pool began with, which would go with the layout's last mesh.
    r.add(gridOf(2), "test:stays");
    frames.settle();
    const uint32_t held = objectsHeld();
    // Each with some of its pieces up, in a page made for it, then removed.
    const TextureHandle map = r.add(noise(TextureInternalFormat::SRGBA8, 2048, 2048), "test:map");
    for (int frame = 0; frame < 3; ++frame) frames.pieces(1);
    REQUIRE(!frames.isUp(map));
    REQUIRE(frames.mirror->deferred() == 1u);
    r.remove(map);
    frames.settle();
    CHECK(frames.mirror->deferred() == 0u);
    frames.letGo();
    CHECK(objectsHeld() == held);
    const MeshHandle grid = r.add(gridOf(300), "test:grid");
    for (int frame = 0; frame < 3; ++frame) frames.pieces(1);
    REQUIRE(!frames.isUp(grid));
    r.remove(grid);
    frames.settle();
    CHECK(frames.mirror->deferred() == 0u);
    frames.letGo();
    CHECK(objectsHeld() == held);
}

TEST("what goes up ahead of need makes the page it needs first, a piece of the Uploads job of its own meter, which makes a pool's next page past FILL_MARK in the same turn, and a layered material's arrays wait for the Fills job, its block through the mirror's stream") {
    Frames frames;
    ResourceManager& r = frames.resources;
    FrameJob& uploads  = frames.mirror->uploadsJob();
    FrameJob& fills    = frames.mirror->fillsJob();
    frames.settle();
    frames.sync();
    CHECK(!uploads.next());
    frames.end();
    // The meters of a frame's Uploads pieces, all it has.
    const auto turn = [&] {
        std::vector<uint8_t> meters;
        frames.sync();
        for (std::optional<FrameJob::Piece> next = uploads.next(); next && meters.size() < LIMIT; next = uploads.next()) {
            meters.push_back(next->meter);
            uploads.run(UINT64_MAX);
        }
        frames.end();
        return meters;
    };

    // A texture of a kind no page holds: the Uploads job's piece is a page of one layer of it, then its pixels, in the same turn.
    const TextureHandle map = r.add(noise(TextureInternalFormat::SRGBA8, 12, 12), "test:map");
    frames.sync();
    std::optional<FrameJob::Piece> piece = uploads.next();
    REQUIRE(piece);
    CHECK(piece->least == GLTexturePages::layerBytes(GLTexturePages::kindOf(r.get(map).params)));
    const uint8_t texturePage = piece->meter;
    uploads.run(UINT64_MAX);
    piece = uploads.next();
    REQUIRE(piece);
    CHECK(piece->least == r.get(map).pixelData.size());
    CHECK(piece->meter != texturePage);
    uploads.run(UINT64_MAX);
    CHECK(!uploads.next());
    frames.end();
    CHECK(frames.isUp(map));

    // A mesh past what its layout's pages hold: the same, the page made at least as big as it.
    const MeshHandle grid = r.add(gridOf(300), "test:grid");
    frames.sync();
    piece = uploads.next();
    REQUIRE(piece);
    CHECK(piece->least >= GLMeshPool::bytesOf(r.get(grid)));
    const uint8_t meshPage = piece->meter;
    uploads.run(UINT64_MAX);
    piece = uploads.next();
    REQUIRE(piece);
    CHECK(piece->meter != meshPage);
    CHECK(piece->least <= GLMeshPool::bytesOf(r.get(grid)));
    frames.end();
    frames.settle();
    CHECK(frames.isUp(grid));

    // Meshes added a frame apiece till one puts their layout's pages past FILL_MARK: the layout's next page follows it in the same turn.
    std::vector<uint8_t> meters;
    for (uint32_t added = 0; added < LIMIT && std::count(meters.begin(), meters.end(), meshPage) == 0; ++added) {
        r.add(gridOf(100), "test:filler" + std::to_string(added));
        meters = turn();
    }
    REQUIRE(meters.size() == 2u);
    CHECK(meters[0] != meshPage);
    CHECK(meters[1] == meshPage);
    CHECK(turn().empty());

    // A second texture of the first's kind: a page of one layer for it, its pixels, then the kind's next page, all its layers taken.
    const TextureHandle second = r.add(noise(TextureInternalFormat::SRGBA8, 12, 12, 2), "test:second");
    meters = turn();
    CHECK(frames.isUp(second));
    REQUIRE(meters.size() == 3u);
    CHECK(meters[0] == texturePage);
    CHECK(meters[1] != texturePage);
    CHECK(meters[2] == texturePage);
    CHECK(turn().empty());

    // A layered material: once its block is up, the Fills job makes its arrays and fills their layers in the same frame, a piece each.
    Written written;
    written.watch(true);
    MaterialAsset layer;
    MaterialAsset ground;
    ground.layers[0] = r.add(std::move(layer), "test:layer");
    const MaterialHandle layered = r.add(std::move(ground), "test:ground");
    frames.sync();
    CHECK(!fills.next());
    Frames::run(uploads, LIMIT);
    REQUIRE(frames.mirror->getMaterial(layered));
    // No buffer: the page their blocks lie in and the stream those go through are made with the mirror.
    CHECK(written.made() == 0u);
    written.watch(false);
    CHECK(frames.mirror->deferred() == 1u);
    uint32_t taken = 0;
    for (std::optional<FrameJob::Piece> fill = fills.next(); fill && taken < LIMIT; fill = fills.next(), ++taken) fills.run(UINT64_MAX);
    CHECK(taken == GLLayerMaps::ARRAYS * (1 + MaterialAsset::MAX_LAYERS));
    CHECK(frames.mirror->deferred() == 0u);
    frames.end();
}

TEST("materials' blocks share pages: one added makes no buffer, a page filled past FILL_MARK has the next made ahead of need, and each draws its own values, edited, past the first page and where a removed one's lay") {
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
}

TEST("a material drawn before any other has gone up draws its own values from a page past the first") {
    Frames frames;
    ResourceManager& r    = frames.resources;
    const MeshHandle grid = r.add(gridOf(1), "test:grid");
    MaterialHandle last;
    for (uint32_t i = 0; !last || last.id() < 2 * MATERIALS_PER_PAGE; ++i) last = r.add(redLook(i + 1), "test:look" + std::to_string(i));
    frames.show(grid, last);
    frames.pieces(0);
    REQUIRE(frames.mirror->getMaterial(last));
    CHECK(redOf(*frames.mirror->getMaterial(last)) == r.get(last).albedo.x);
}

TEST("the materials a frame draws, more than a region of their blocks' stream holds, each draw their own values, and the stream is not made larger") {
    Frames frames;
    ResourceManager& r    = frames.resources;
    const MeshHandle grid = r.add(gridOf(1), "test:grid");
    std::vector<MaterialHandle> looks;
    const auto show = [&] {
        const auto index = static_cast<uint32_t>(looks.size());
        looks.push_back(r.add(redLook(index + 1), "test:look" + std::to_string(index)));
        frames.show(grid, looks.back());
    };
    // The first frame, left out of the count.
    show();
    frames.pieces(0);
    Written written;
    written.watch(true);
    while (looks.size() <= 2 * BAND_BYTES / sizeof(MaterialUBO)) show();
    frames.pieces(0);
    // The pages their blocks lie in, the first made with the mirror.
    CHECK(written.made() == looks.back().id() / MATERIALS_PER_PAGE);
    size_t own = 0;
    for (size_t i = 0; i < looks.size(); ++i) {
        if (redOf(*frames.mirror->getMaterial(looks[i])) == static_cast<float>(i + 1)) ++own;
    }
    CHECK(own == looks.size());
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

TEST("a texture emptied, changed or removed while its pieces go up puts up none of what it held, and what it drew stays till the new is whole") {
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
}

TEST("a commit saying where a texture changed goes up ahead of need as one saying nothing does where its regions are past a band, and in one piece of their bytes where they are not: needed now, it goes up there alone, however often said and however large") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map = r.add(noise(TextureInternalFormat::SRGBA8, 2048, 2048), "test:map");
    REQUIRE(r.get(map).pixelData.size() > 2 * BAND_BYTES);
    // A kind no page holds: its page is the first piece, of a meter of its own.
    frames.sync();
    const std::optional<FrameJob::Piece> first = frames.mirror->uploadsJob().next();
    frames.end();
    REQUIRE(first);
    REQUIRE(first->least == GLTexturePages::layerBytes(GLTexturePages::kindOf(r.get(map).params)));
    // Its own pieces until it is up, a piece a frame, the pool's page pieces not counted.
    const auto ownUntilUp = [&] {
        uint32_t own = 0;
        for (uint32_t frame = 0; !frames.isUp(map) && frame < LIMIT; ++frame) {
            const std::vector<uint8_t> meters = frames.pieces(1);
            own += static_cast<uint32_t>(std::count_if(meters.begin(), meters.end(), [&](uint8_t meter) { return meter != first->meter; }));
        }
        return own;
    };
    CHECK(ownUntilUp() > 2u);
    r.commit(map);
    const uint32_t unsaid = ownUntilUp();
    r.commit(map, GridRegion{0, 0, 2047, 2047});
    CHECK(ownUntilUp() == unsaid);
    CHECK(unsaid > 2u);
    // One within a band goes up in one piece, of its bytes alone.
    const GridRegion corner{0, 0, 15, 15};
    r.commit(map, corner);
    frames.sync();
    const std::optional<FrameJob::Piece> piece = frames.mirror->uploadsJob().next();
    REQUIRE(piece);
    CHECK(piece->least == GLAssetTexture::carriedBytes(r.get(map), corner));
    frames.mirror->uploadsJob().run(UINT64_MAX);
    frames.end();
    CHECK(frames.isUp(map));
    // Needed now, every texel changed but a region past a band said, twice: it goes up there alone, the rest as it was drawn.
    const GridRegion most{0, 0, 1535, 2047};
    REQUIRE(GLAssetTexture::carriedBytes(r.get(map), most) > BAND_BYTES);
    const TextureAsset next = noise(TextureInternalFormat::SRGBA8, 2048, 2048, 9);
    TextureAsset said(r.get(map));
    const size_t pitch = rowBytesOf(said.params.internalFormat, said.params.width);
    const size_t width = rowBytesOf(said.params.internalFormat, most.i1 + 1);
    for (size_t row = 0; row < said.params.height; ++row) {
        std::copy_n(next.pixelData.begin() + row * pitch, width, said.pixelData.begin() + row * pitch);
    }
    r.edit(map).pixelData = next.pixelData;
    r.commit(map, most);
    r.commit(map, most);
    frames.mirror->ensureTexture(map, r);
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLAssetTexture there(pages, said);
    CHECK(apart(frames.mirror->getTexture(map)->place(), there.place()) == "");
}

TEST("regions written ahead of need go up a texture's a piece, each of its regions' bytes") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const GridRegion region{0, 0, 127, 127};
    constexpr uint32_t COUNT = 5;
    std::vector<TextureHandle> maps;
    for (uint32_t i = 0; i < COUNT; ++i) maps.push_back(r.add(noise(TextureInternalFormat::SRGBA8, 256, 256), "test:map" + std::to_string(i)));
    frames.settle();
    const auto up = [&] { return static_cast<uint32_t>(std::count_if(maps.begin(), maps.end(), [&](const TextureHandle& map) { return frames.isUp(map); })); };
    REQUIRE(up() == COUNT);
    for (const TextureHandle& map : maps) r.commit(map, region);
    CHECK(up() == 0u);
    for (uint32_t frame = 1; frame <= COUNT; ++frame) {
        frames.pieces(1);
        CHECK(up() == frame);
        CHECK(frames.mirror->deferred() == COUNT - frame);
    }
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

TEST("a layer's map changed in play is filled into the arrays of the materials it layers, out of the eye's view too") {
    Frames frames;
    ResourceManager& r = frames.resources;
    TextureAsset red   = solid({200, 0, 0, 255});
    red.params.internalFormat = TextureInternalFormat::SRGBA8;
    const TextureHandle map = r.add(std::move(red), "test:map");
    MaterialAsset layer;
    layer.albedoTexture = map;
    MaterialAsset ground;
    ground.layers[1] = r.add(std::move(layer), "test:layer");
    const MaterialHandle layered = r.add(std::move(ground), "test:ground");
    // The red of its second layer's albedo, 0..255, once nothing waits.
    const auto shown = [&] {
        frames.settle();
        CHECK(frames.mirror->deferred() == 0u);
        frames.mirror->getMaterial(layered)->bindTextures(*frames.mirror);
        glActiveTexture(GL_TEXTURE0 + GLBindings::LayerTextureSlots::COLOR);
        GLint array = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array);
        std::array<uint8_t, 4> held{};
        glGetTextureSubImage(static_cast<GLuint>(array), 0, 0, 0, 1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(held), held.data());
        return static_cast<int>(held[0]);
    };
    CHECK(std::abs(shown() - 200) <= 1);
    r.edit(map).pixelData = solid({90, 0, 0, 255}).pixelData;
    r.commit(map);
    CHECK(std::abs(shown() - 90) <= 1);
}

TEST("a layered material's arrays take its largest map's size, however wide, so no layer is read coarser than it was made") {
    constexpr uint32_t WIDE = 4096;
    Frames frames;
    ResourceManager& r = frames.resources;
    MaterialAsset layer;
    layer.albedoTexture = r.add(noise(TextureInternalFormat::SRGBA8, WIDE, 4), "test:wide");
    MaterialAsset ground;
    ground.layers[0] = r.add(std::move(layer), "test:layer");
    const MaterialHandle layered = r.add(std::move(ground), "test:ground");
    frames.settle();
    frames.mirror->getMaterial(layered)->bindTextures(*frames.mirror);
    glActiveTexture(GL_TEXTURE0 + GLBindings::LayerTextureSlots::COLOR);
    GLint array = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array);
    GLint width  = 0;
    GLint height = 0;
    glGetTextureLevelParameteriv(static_cast<GLuint>(array), 0, GL_TEXTURE_WIDTH, &width);
    glGetTextureLevelParameteriv(static_cast<GLuint>(array), 0, GL_TEXTURE_HEIGHT, &height);
    CHECK(width == static_cast<GLint>(WIDE));
    CHECK(height == 4);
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

TEST("a mesh or a material is coming until it has a whole copy, a map of it still decoding among what it waits for, and not as it changes, nor for a map that cannot go up, nor once it is gone") {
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
    // Nothing is left to do for them, and they are coming: the map is not decoded.
    frames.settle();
    CHECK(!frames.mirror->isComing(grid));
    for (const MaterialHandle& each : {look, layered}) {
        CHECK(frames.mirror->getMaterial(each));
        CHECK(frames.mirror->isComing(each));
    }
    // Its arrays are not filled without it, to be made again at its size.
    CHECK(!frames.mirror->getMaterial(layered)->layerMaps()->isFilled());
    changeTo(r, map, redMap(40, 64));
    idle();
    for (const MaterialHandle& each : {look, layered}) CHECK(frames.mirror->isComing(each));
    frames.settle();
    for (const MaterialHandle& each : {look, layered}) CHECK(!frames.mirror->isComing(each));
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
}

TEST("a mesh still decoding has no copy, seen or not, and is coming until its vertices are up, or until its file turns out to hold none") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const auto decoding = [&](const std::string& name) {
        MeshAsset mesh;
        mesh.loading = true;
        return r.add(std::move(mesh), name);
    };
    const MeshHandle seen   = decoding("test:seen");
    const MeshHandle unseen = decoding("test:unseen");
    const MeshHandle broken = decoding("test:broken");
    frames.show(seen, r.add(MaterialAsset{}, "test:look"));
    frames.settle();
    for (const MeshHandle& each : {seen, unseen, broken}) {
        CHECK(!frames.mirror->getMesh(each));
        CHECK(frames.mirror->isComing(each));
    }
    const uint64_t meshes = frames.mirror->meshesRevision();
    frames.settle();
    CHECK(frames.mirror->meshesRevision() == meshes);
    // As AsyncLoaderSystem lands them.
    for (const MeshHandle& each : {seen, unseen}) {
        MeshAsset read = gridOf(4);
        r.swapValue(each, read);
    }
    r.edit(broken).loading = false;
    r.commit(broken);
    frames.settle();
    for (const MeshHandle& each : {seen, unseen, broken}) {
        CHECK(!frames.mirror->isComing(each));
        REQUIRE(frames.mirror->getMesh(each));
        CHECK(frames.mirror->getMesh(each)->triangles() == r.get(each).indices.size() / 3);
    }
    CHECK(frames.mirror->meshesRevision() > meshes);
}

TEST("a layered material whose block is up, the last in the queue, is coming, and what was queued with it not up, until its arrays are whole, its look another as they are") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map = r.add(noise(TextureInternalFormat::SRGBA8, 64, 64), "test:map");
    frames.settle();
    const uint64_t before = frames.mirror->queued();
    CHECK(frames.mirror->leftUpTo(before) == 0u);
    const MaterialHandle layered = layeredOf(r, {map}, "test:ground");
    frames.sync();
    const uint64_t mark = frames.mirror->queued();
    // Its layer and it.
    CHECK(mark == before + 2);
    CHECK(frames.mirror->leftUpTo(before) == 0u);
    CHECK(frames.mirror->leftUpTo(mark) > 0u);
    Frames::run(frames.mirror->uploadsJob(), LIMIT);
    REQUIRE(frames.mirror->getMaterial(layered));
    CHECK(frames.mirror->deferred() == 1u);
    CHECK(frames.mirror->isComing(layered));
    CHECK(frames.mirror->leftUpTo(mark) > 0u);
    // Neutral arrays in the place of its own.
    CHECK(layerReds(*frames.mirror, layered) == std::array<uint32_t, MaterialAsset::MAX_LAYERS>({255, 255, 255, 255}));
    const uint64_t look    = frames.mirror->getMaterial(layered)->look();
    const uint64_t looks   = frames.mirror->looksRevision();
    const uint64_t casters = frames.mirror->castersRevision();
    Frames::run(frames.mirror->fillsJob(), LIMIT);
    CHECK(frames.mirror->deferred() == 0u);
    CHECK(!frames.mirror->isComing(layered));
    CHECK(frames.mirror->leftUpTo(mark) == 0u);
    CHECK(frames.mirror->getMaterial(layered)->look() != look);
    CHECK(frames.mirror->looksRevision() != looks);
    CHECK(frames.mirror->castersRevision() == casters);
    frames.end();
}

TEST("what was queued by a mark is up, a layered material with its arrays whole, though one of it is committed every frame and another asset comes every frame, and the revisions move meanwhile") {
    Frames frames;
    ResourceManager& r = frames.resources;
    frames.settle();
    const uint64_t looks = frames.mirror->looksRevision();
    const TextureHandle restless = r.add(noise(TextureInternalFormat::SRGBA8, 2048, 2048), "test:restless");
    REQUIRE(r.get(restless).pixelData.size() > 2 * BAND_BYTES);
    const TextureHandle map = r.add(redMap(40, 64), "test:map");
    const MaterialHandle layered = layeredOf(r, {map}, "test:ground");
    frames.sync();
    const uint64_t mark = frames.mirror->queued();
    frames.end();
    uint32_t taken = 0;
    uint32_t left  = frames.mirror->leftUpTo(mark);
    bool fell = true;  // What came since added nothing to what was left of the mark.
    for (; taken < LIMIT && left > 0u; ++taken) {
        r.commit(restless);
        r.add(MaterialAsset{}, "test:new" + std::to_string(taken));
        frames.pieces(1);
        fell = fell && frames.mirror->leftUpTo(mark) <= left;
        left = frames.mirror->leftUpTo(mark);
    }
    std::printf("  up after %u frames\n", taken);
    REQUIRE(left == 0u);
    CHECK(fell);
    CHECK(frames.mirror->getTexture(restless));
    CHECK(frames.isUp(map));
    CHECK(!frames.mirror->isComing(layered));
    CHECK(std::abs(static_cast<int>(layerReds(*frames.mirror, layered)[0]) - 40) <= 1);
    // Those that came since wait still.
    CHECK(frames.mirror->deferred() > 0u);
    CHECK(frames.mirror->leftUpTo(frames.mirror->queued()) > 0u);
    CHECK(frames.mirror->looksRevision() != looks);
}

TEST("a layered material removed, or of layers no more, has its arrays freed one a frame, once no frame in flight reads them") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map = r.add(redMap(40, 16), "test:map");
    frames.settle();
    const uint32_t neutral = texturesOf("layer_maps");
    const MaterialHandle removed = layeredOf(r, {map}, "test:ground");
    const MaterialHandle changed = layeredOf(r, {map}, "test:field");
    frames.settle();
    const uint32_t both = neutral + 2 * static_cast<uint32_t>(GLLayerMaps::ARRAYS);
    REQUIRE(texturesOf("layer_maps") == both);
    r.remove(removed);
    r.edit(changed).layers = {};
    r.commit(changed);
    for (uint32_t frame = 0; frame < RETIRE_FRAMES; ++frame) {
        frames.fills(1);
        CHECK(texturesOf("layer_maps") == both);
    }
    for (uint32_t left = both; left > neutral; --left) {
        frames.fills(1);
        CHECK(texturesOf("layer_maps") == left - 1);
    }
    frames.settle();
    CHECK(texturesOf("layer_maps") == neutral);
}

TEST("layered materials whose layers' maps take another size every frame leave no more of the arrays replaced than the frames in flight may read, with one piece of the fills a frame as with them all") {
    for (const uint32_t pieces : {1u, LIMIT}) {
        Frames frames;
        ResourceManager& r = frames.resources;
        const std::array<TextureHandle, 2> maps = {r.add(redMap(40, 16), "test:first"), r.add(redMap(90, 16), "test:second")};
        const std::array<MaterialHandle, 2> grounds = {layeredOf(r, {maps[0]}, "test:ground"), layeredOf(r, {maps[1]}, "test:field")};
        frames.settle();
        // The albedo arrays, each by the one view it is read through.
        const uint32_t settled = texturesOf("layer_maps_srgb");
        for (uint32_t frame = 0; frame < 100; ++frame) {
            for (const TextureHandle& map : maps) changeTo(r, map, redMap(40, frame % 2 == 0 ? 32 : 16));
            frames.fills(pieces);
        }
        const uint32_t left = texturesOf("layer_maps_srgb");
        std::printf("  %u once settled, %u after\n", settled, left);
        // A frame replaces each material's array once at the most, and none is replaced while one that no frame in flight reads is still to be freed.
        CHECK(left <= settled + grounds.size() * RETIRE_FRAMES);
    }
}

TEST("a layer's map of another size, seen or not, leaves a layered material drawn with the arrays it had, whole, until the ones that replace them are, a piece a frame, and the old go once no frame in flight reads them") {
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
    }
}

TEST("a layered material whose map changes every frame holds back no other's layers, a layer filled a frame") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle restless = r.add(redMap(1, 64), "test:restless");
    const TextureHandle other    = r.add(redMap(1, 64), "test:other");
    const MaterialHandle first  = layeredOf(r, {restless}, "test:first");
    const MaterialHandle second = layeredOf(r, {other}, "test:second");
    frames.settle();
    const auto red = [&](const MaterialHandle& layered) { return static_cast<int>(layerReds(*frames.mirror, layered)[0]); };
    changeTo(r, other, redMap(250, 64));
    uint32_t frame = 0;
    for (; frame < LIMIT && red(second) < 249; ++frame) {
        changeTo(r, restless, redMap(static_cast<uint8_t>(100 + frame % 100), 64));
        frames.fills(1);
    }
    CHECK(frame == 2u);
    // The one that changed every frame was filled in its turn too.
    CHECK(red(first) >= 99);
}

TEST("a layered material's arrays take another anisotropy where they stand, what they hold kept") {
    const Device device;
    if (Vkm::OpenGL::maxSupportedAnisotropy() < 16.0f) skip("the driver filters at less than 16x");
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");

    // One layer with an albedo map; the surface array is filled flat.
    const std::vector<uint8_t> gray(8 * 8 * 4, 128);
    Vkm::OpenGL::Texture albedo("albedo", {GL_TEXTURE_2D_ARRAY, GL_RGBA8, 8, 8, 1, 1});
    albedo.upload(0, GL_RGBA, GL_UNSIGNED_BYTE, gray.data());
    GLLayerMaps::Layers layers(MaterialAsset::MAX_LAYERS);
    layers[0].albedo = {{&albedo, 0}, 1};
    GLSpentTextures spent;
    GLLayerMaps     maps(GLLayerMaps::Use::Layers);
    maps.build(layers, copy, 1.0f, spent);

    // The array a unit samples, as bind() left it.
    const auto sampled = [](uint32_t unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        GLint name = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &name);
        return static_cast<GLuint>(name);
    };
    const auto degree = [](GLuint array) {
        GLfloat value = 0.0f;
        glGetTextureParameterfv(array, GL_TEXTURE_MAX_ANISOTROPY, &value);
        return value;
    };
    maps.bind(maps);
    const GLuint color   = sampled(GLBindings::LayerTextureSlots::COLOR);
    const GLuint surface = sampled(GLBindings::LayerTextureSlots::SURFACE);
    CHECK(degree(color) == 1.0f);

    // A mark no copy writes, which an array made again would not hold.
    const std::array<uint8_t, 4> mark = {7, 11, 13, 17};
    glClearTexImage(surface, 0, GL_RGBA, GL_UNSIGNED_BYTE, mark.data());
    maps.setAnisotropy(16.0f);
    maps.bind(maps);
    CHECK(sampled(GLBindings::LayerTextureSlots::COLOR) == color);
    CHECK(degree(color) == 16.0f);
    CHECK(degree(surface) == MAX_DATA_ANISOTROPY);
    std::array<uint8_t, 4> held{};
    glGetTextureSubImage(surface, 0, 0, 0, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(held), held.data());
    CHECK(held == mark);
}

TEST("a layered material's arrays are made and filled a piece at a time, each array made before its layers, a neutral one bound in the place of one not filled yet, and a layer filled again only where its map changed") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");

    // The color array as big as its map; the surface array, with no map, of the least size.
    constexpr uint32_t SIDE  = 64;
    constexpr uint32_t EMPTY = 4;
    const std::vector<uint8_t> gray(SIDE * SIDE * 4, 128);
    Vkm::OpenGL::Texture albedo("albedo", {GL_TEXTURE_2D_ARRAY, GL_RGBA8, SIDE, SIDE, 1, 1});
    albedo.upload(0, GL_RGBA, GL_UNSIGNED_BYTE, gray.data());
    GLLayerMaps::Layers layers(MaterialAsset::MAX_LAYERS);
    for (uint32_t i = 0; i < MaterialAsset::MAX_LAYERS; ++i) layers[i].albedo = {{&albedo, 0}, 1};
    const std::array<uint32_t, GLLayerMaps::ARRAYS> sides = {SIDE, EMPTY};
    // What a layer's fill writes: its whole chain.
    const auto chain = [](uint32_t side) {
        uint64_t texels = 0;
        for (uint32_t level = 0; level < mipChainLength(side, side); ++level) texels += uint64_t{mipExtent(side, level)} * mipExtent(side, level);
        return texels;
    };

    // None made: the first piece makes the first array, and the neutral arrays are bound in their place: white and unoccluded, and a flat normal beside ones.
    GLSpentTextures spent;
    GLLayerMaps     neutral(GLLayerMaps::Use::Layers);
    neutral.build({}, copy, 1.0f, spent);
    GLLayerMaps unmade(GLLayerMaps::Use::Layers);
    const std::optional<GLLayerMaps::Work> first = unmade.next(layers);
    REQUIRE(first);
    CHECK(first->array == 0u);
    CHECK(!first->layer);
    const std::array<uint32_t, GLLayerMaps::ARRAYS> units = {
        GLBindings::LayerTextureSlots::COLOR,
        GLBindings::LayerTextureSlots::SURFACE
    };
    const std::array<std::array<uint8_t, 4>, GLLayerMaps::ARRAYS> empty = {{{255, 255, 255, 255}, {128, 128, 255, 255}}};
    for (const uint32_t unit : units) albedo.bindSlot(unit);
    unmade.bind(neutral);
    for (size_t a = 0; a < units.size(); ++a) {
        glActiveTexture(GL_TEXTURE0 + units[a]);
        GLint bound = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &bound);
        REQUIRE(bound != 0);
        for (uint32_t layer = 0; layer < MaterialAsset::MAX_LAYERS; ++layer) {
            std::array<uint8_t, 4> texel{};
            const auto name = static_cast<GLuint>(bound);
            glGetTextureSubImage(name, 0, 0, 0, static_cast<GLint>(layer), 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sizeof(texel), texel.data());
            for (size_t channel = 0; channel < empty[a].size(); ++channel) CHECK(std::abs(int{texel[channel]} - int{empty[a][channel]}) <= 1);
        }
    }

    // A piece at a time, in turn: each array made, then each of its layers filled, and none of its own bound till the last.
    GLLayerMaps maps(GLLayerMaps::Use::Layers);
    for (size_t a = 0; a < GLLayerMaps::ARRAYS; ++a) {
        std::optional<GLLayerMaps::Work> work = maps.next(layers);
        REQUIRE(work);
        CHECK(work->array == a);
        CHECK(!work->layer);
        CHECK(work->texels == MaterialAsset::MAX_LAYERS * chain(sides[a]));
        maps.run(*work, layers, copy, 1.0f, spent);
        for (uint32_t layer = 0; layer < MaterialAsset::MAX_LAYERS; ++layer) {
            work = maps.next(layers);
            REQUIRE(work);
            CHECK(work->array == a);
            CHECK(work->layer == layer);
            CHECK(work->texels == chain(sides[a]));
            CHECK(!maps.isFilled());
            if (a == 0) CHECK(albedoArray(maps) == 0u);
            maps.run(*work, layers, copy, 1.0f, spent);
        }
    }
    CHECK(!maps.next(layers));
    CHECK(maps.isFilled());
    CHECK(albedoArray(maps) != 0u);

    // A mark no copy writes, in the surface array: a layer's albedo arriving again refills that layer of the color array alone.
    maps.bind(maps);
    glActiveTexture(GL_TEXTURE0 + GLBindings::LayerTextureSlots::SURFACE);
    GLint surface = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &surface);
    const std::array<uint8_t, 4> mark = {7, 11, 13, 17};
    glClearTexImage(static_cast<GLuint>(surface), 0, GL_RGBA, GL_UNSIGNED_BYTE, mark.data());
    layers[2].albedo.upload = 2;
    const std::optional<GLLayerMaps::Work> again = maps.next(layers);
    REQUIRE(again);
    CHECK(again->array == 0u);
    CHECK(again->layer == 2u);
    maps.run(*again, layers, copy, 1.0f, spent);
    CHECK(!maps.next(layers));
    std::array<uint8_t, 4> held{};
    glGetTextureSubImage(
        static_cast<GLuint>(surface),
        0,
        0,
        0,
        0,
        1,
        1,
        1,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        sizeof(held),
        held.data()
    );
    CHECK(held == mark);
}

TEST("a decal's material is up in the frame that lays it, and its maps ahead of need, as its decals wait for the arrays") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle map = r.add(redMap(40, 16), "test:map");
    MaterialAsset paint;
    paint.albedoTexture = map;
    const MaterialHandle laid = r.add(std::move(paint), "test:paint");
    frames.decals = {laid};
    frames.sync();
    CHECK(frames.mirror->getMaterial(laid));
    CHECK(!frames.mirror->getTexture(map));
    frames.end();
    frames.settle();
    CHECK(frames.mirror->getTexture(map));
    const std::optional<uint32_t> layer = frames.mirror->decalLayerOf(laid);
    REQUIRE(layer);
    CHECK(frames.mirror->decalMaps().mapsAt(*layer).albedo);
}

TEST("a decals' material that takes another's layer has none of its maps drawn: the layer holds none until its own are in") {
    Frames frames;
    ResourceManager& r = frames.resources;
    MaterialAsset scorch;
    scorch.albedoTexture = r.add(redMap(200, 16), "test:scorched");
    scorch.normalTexture = r.add(noise(TextureInternalFormat::RG8, 16, 16), "test:bumps");
    MaterialAsset hole;
    hole.albedoTexture = r.add(redMap(40, 16), "test:holed");
    const MaterialHandle first  = r.add(std::move(scorch), "test:scorch");
    const MaterialHandle second = r.add(std::move(hole), "test:hole");
    frames.decals = {first};
    frames.settle();
    const std::optional<uint32_t> layer = frames.mirror->decalLayerOf(first);
    REQUIRE(layer);
    const auto held = [&] { return frames.mirror->decalMaps().mapsAt(*layer); };
    CHECK(held().albedo);
    CHECK(held().normal);

    // The first's last decal gone and the second's first laid, in a frame with no time for a fill.
    frames.decals = {second};
    frames.sync();
    frames.end();
    CHECK(frames.mirror->decalLayerOf(second) == layer);
    CHECK(!held().albedo);
    CHECK(!held().normal);
    frames.settle();
    CHECK(held().albedo);
    CHECK(!held().normal);
}

TEST("a decal's map that cannot go up, or that was removed, is in the arrays as the checker, so no decal waits for one that never comes") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle empty = r.add(TextureAsset{}, "test:empty");
    const TextureHandle gone  = r.add(redMap(40, 16), "test:gone");
    MaterialAsset torn;
    torn.albedoTexture = empty;
    MaterialAsset bare;
    bare.albedoTexture = gone;
    frames.decals      = {r.add(std::move(torn), "test:torn"), r.add(std::move(bare), "test:bare")};
    r.remove(gone);
    frames.settle();
    for (const MaterialHandle& paint : frames.decals) {
        const std::optional<uint32_t> layer = frames.mirror->decalLayerOf(paint);
        REQUIRE(layer);
        CHECK(frames.mirror->decalMaps().mapsAt(*layer).albedo);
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

TEST("a layered material first shown in play, a layer's map still decoding, draws with its layers' factors, as it does where they have no maps") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addSun(scene);
    addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 0.0f, 0.0f});
    const EntityId floor = addFloor(scene, shapes, material(r, "test:plain", glm::vec3(0.5f)));
    const auto first = [](uint32_t, uint32_t) { return glm::vec4(1.0f, 0.0f, 0.0f, 0.0f); };
    constexpr int SETTLE = 8;  // Frames from a change to its picture.
    MaterialHandle layer;
    Picture decoding;
    Picture mapless;
    screen.play(UNDER_WAY + 2 * SETTLE, [&](int frame) {
        if (frame == UNDER_WAY) {
            TextureAsset map;
            map.loading = true;
            layer       = material(r, "test:red", {0.8f, 0.05f, 0.05f});
            r.edit(layer).albedoTexture = r.add(std::move(map), "test:decoding");
            MaterialAsset blended;
            blended.layers[0]    = layer;
            blended.layerWeights = texture(r, "test:weights", 4, TextureUsage::Data, first);
            scene.get<Mesh>(floor).material = r.add(std::move(blended), "test:blended");
        }
        if (frame == UNDER_WAY + SETTLE) {
            decoding = screen.picture();
            r.edit(layer).albedoTexture = {};
            r.commit(layer);
        }
        if (frame == UNDER_WAY + 2 * SETTLE) mapless = screen.picture();
    });
    REQUIRE(!mapless.rgb.empty());
    const glm::vec3 seen = decoding.mean(Rect::around({decoding.width / 2, decoding.height / 2}, 10));
    std::printf("  %.1f %.1f %.1f, %.4f of the frame apart from one without maps\n", seen.x, seen.y, seen.z, differing(decoding, mapless));
    CHECK(seen.x > 2.0f * seen.y);
    CHECK(seen.x > 40.0f);
    CHECK(differing(decoding, mapless) < 0.001f);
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

TEST("a layer's map of another size has its array made and filled beside the one drawn, which stays as it was until every layer of the new is in, whatever the maps become meanwhile, and goes once no frame in flight reads it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");
    const Vkm::OpenGL::Texture small = grayMap(64, 50);
    const Vkm::OpenGL::Texture large = grayMap(128, 100);
    const Vkm::OpenGL::Texture huge  = grayMap(256, 150);
    GLLayerMaps::Layers layers(MaterialAsset::MAX_LAYERS);
    for (GLLayerMaps::Layer& layer : layers) layer.albedo = {{&small, 0}, 1};
    GLSpentTextures spent;
    GLLayerMaps     maps(GLLayerMaps::Use::Layers);
    maps.build(layers, copy, 1.0f, spent);
    using Reds = std::array<int, MaterialAsset::MAX_LAYERS>;
    const Reds     first = {50, 50, 50, 50};
    const GLuint   drawn = albedoArray(maps);
    const uint64_t look  = maps.look();
    CHECK(layerReds(maps) == first);

    // The piece next in turn, of the albedo's array alone.
    const auto run = [&] {
        const std::optional<GLLayerMaps::Work> work = maps.next(layers);
        REQUIRE(work);
        CHECK(work->array == 0u);
        maps.run(*work, layers, copy, 1.0f, spent);
        return work->layer;
    };
    const auto isAsBefore = [&] { return maps.isFilled() && albedoArray(maps) == drawn && layerReds(maps) == first && maps.look() == look; };
    layers[1].albedo = {{&large, 0}, 2};
    CHECK(!run());
    CHECK(isAsBefore());
    CHECK(run() == 0u);
    CHECK(run() == 1u);
    CHECK(isAsBefore());
    // A layer in already changes, and one to come outgrows the array begun: it is filled to its end all the same.
    layers[0].albedo = {{&large, 0}, 3};
    layers[2].albedo = {{&huge, 0}, 4};
    CHECK(run() == 2u);
    CHECK(isAsBefore());
    CHECK(run() == 3u);
    const GLuint second = albedoArray(maps);
    CHECK(second != drawn);
    CHECK(layerReds(maps) == Reds({50, 100, 150, 50}));
    CHECK(maps.look() != look);

    // Then another for the map that outgrew it, beside it the same way.
    CHECK(!run());
    CHECK(albedoArray(maps) == second);
    maps.build(layers, copy, 1.0f, spent);
    CHECK(layerReds(maps) == Reds({100, 100, 150, 50}));

    // A smaller one is made where none of the maps is that large.
    const GLuint third = albedoArray(maps);
    CHECK(third != second);
    layers[2].albedo = {{&small, 0}, 5};
    CHECK(!run());
    CHECK(albedoArray(maps) == third);
    maps.build(layers, copy, 1.0f, spent);
    CHECK(layerReds(maps) == Reds({100, 100, 50, 50}));

    // The replaced go a frame each, the oldest first.
    for (uint32_t frame = 1; frame < RETIRE_FRAMES; ++frame) spent.endFrame();
    CHECK(!spent.next());
    for (const GLuint replaced : {drawn, second, third}) {
        spent.endFrame();
        CHECK(glIsTexture(replaced) == GL_TRUE);
        REQUIRE(spent.next());
        CHECK(spent.run(UINT64_MAX) > 0u);
        CHECK(glIsTexture(replaced) == GL_FALSE);
    }
    CHECK(spent.count() == 0u);
}

TEST("a layer's map of another size at every look has an array made for it once at the most before what another layered material's map, or another array's, has waited for is filled") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");
    const Vkm::OpenGL::Texture small = grayMap(16, 50);
    const Vkm::OpenGL::Texture large = grayMap(32, 100);
    GLLayerMaps::Layers layers(MaterialAsset::MAX_LAYERS);
    layers[0].albedo = {{&small, 0}, 1};
    layers[2].normal = {{&small, 0}, 2};
    GLSpentTextures spent;
    GLLayerMaps     maps(GLLayerMaps::Use::Layers);
    maps.build(layers, copy, 1.0f, spent);
    layers[2].normal.upload = 3;
    // The array made, its layers filled, then the other's.
    uint32_t pieces = 0;
    for (bool filled = false; !filled && pieces < 32; ++pieces) {
        layers[0].albedo = {{pieces % 2 == 0 ? &large : &small, 0}, 4 + pieces};
        const std::optional<GLLayerMaps::Work> work = maps.next(layers);
        REQUIRE(work);
        filled = work->array == 1 && work->layer == 2u;
        maps.run(*work, layers, copy, 1.0f, spent);
    }
    CHECK(pieces == 1 + MaterialAsset::MAX_LAYERS + 1);
}

TEST("of a layered material's layers whose maps changed, the one filled the longest ago is next, so a map that changes every frame holds back no other") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    Vkm::OpenGL::ComputeShader copy("offline/layer_maps");
    const Vkm::OpenGL::Texture dark  = grayMap(16, 50);
    const Vkm::OpenGL::Texture light = grayMap(16, 200);
    GLLayerMaps::Layers layers(MaterialAsset::MAX_LAYERS);
    for (GLLayerMaps::Layer& layer : layers) layer.albedo = {{&dark, 0}, 1};
    GLSpentTextures spent;
    GLLayerMaps     maps(GLLayerMaps::Use::Layers);
    maps.build(layers, copy, 1.0f, spent);
    layers[3].albedo = {{&light, 0}, 2};
    std::vector<uint32_t> filled;
    for (uint64_t frame = 0; frame < 3; ++frame) {
        layers[0].albedo.upload = 3 + frame;
        const std::optional<GLLayerMaps::Work> work = maps.next(layers);
        REQUIRE(work);
        REQUIRE(work->layer);
        filled.push_back(*work->layer);
        maps.run(*work, layers, copy, 1.0f, spent);
    }
    CHECK(filled == std::vector<uint32_t>({0, 3, 0}));
    CHECK(layerReds(maps) == std::array<int, MaterialAsset::MAX_LAYERS>({50, 50, 50, 200}));
}

TEST("what is committed every frame out of the eye's view, one past a band or many of a piece each, goes up whole in the order it came, none again before each had its turn, and is up as it is once it holds still") {
    for (const uint32_t count : {1u, 40u}) {
        Frames frames;
        ResourceManager& r  = frames.resources;
        const uint32_t side = count == 1 ? 2048 : 64;
        std::vector<TextureHandle> written;
        for (uint32_t i = 0; i < count; ++i) {
            written.push_back(r.add(noise(TextureInternalFormat::SRGBA8, side, side, i + 1), "test:written" + std::to_string(i)));
        }
        frames.settle();
        const auto isUp = [&](const TextureHandle& each) { return frames.isUp(each); };
        CHECK(std::all_of(written.begin(), written.end(), isUp));
        std::vector<uint64_t> shown;
        for (const TextureHandle& each : written) shown.push_back(frames.mirror->textureUploadId(each));
        // A piece a frame, so at most one goes up a frame, the first in turn. The one past a band takes four: a page for its pieces, its first piece, the kind's next page, then all of it whole.
        uint32_t frame = 0;
        for (uint32_t next = 0; next < count && frame < LIMIT; ++frame) {
            for (const TextureHandle& each : written) r.commit(each);
            frames.pieces(1);
            for (uint32_t i = 0; i < count; ++i) {
                const uint64_t upload = frames.mirror->textureUploadId(written[i]);
                if (upload == std::exchange(shown[i], upload)) continue;
                CHECK(i == next);
                next = i + 1;
            }
        }
        std::printf("  %u up again after %u frames\n", count, frame);
        CHECK(frame == (count == 1 ? 4u : count));
        frames.settle();
        CHECK(std::all_of(written.begin(), written.end(), isUp));
    }
}

TEST("a font goes up ahead of need, before any text names it") {
    Frames frames;
    FontAsset font;
    font.atlasWidth  = 64;
    font.atlasHeight = 32;
    font.atlasPixels.assign(size_t{64} * 32, 255);
    const FontHandle loaded = frames.resources.add(std::move(font), "test:font");
    frames.settle();
    const Vkm::OpenGL::Texture* atlas = frames.mirror->getFontAtlas(loaded);
    REQUIRE(atlas);
    CHECK(atlas->width() == 64u);
    CHECK(atlas->height() == 32u);
}

TEST("a map that will not load has its checker made before anything draws it") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureHandle none = r.add(TextureAsset{}, "test:none");
    MaterialAsset look;
    look.albedoTexture = none;
    // As a preview asks, no frame synced before it.
    frames.mirror->ensureDrawn(r.add(gridOf(1), "test:grid"), r.add(std::move(look), "test:look"), r);
    // A pass's state and viewport as it asks what to draw with: an upload draws, so one made then would leave its own.
    Vkm::OpenGL::setDefaultState(GL_LESS, GL_FRONT);
    glViewport(1, 2, 3, 4);
    const GLAssetTexture& shown = frames.mirror->textureOrMissing(none);
    GLint compared = 0, culled = 0, viewport[4] = {};
    glGetIntegerv(GL_DEPTH_FUNC, &compared);
    glGetIntegerv(GL_CULL_FACE_MODE, &culled);
    glGetIntegerv(GL_VIEWPORT, viewport);
    CHECK(compared == GL_LESS);
    CHECK(culled == GL_FRONT);
    CHECK(viewport[0] == 1);
    CHECK(viewport[2] == 3);
    CHECK(shown.place().page != nullptr);
}

TEST("a texture wider than a driver holds, or whose pixels are not its levels', is refused with what is wrong, and the next of its format goes up whole") {
    Frames frames;
    ResourceManager& r = frames.resources;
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

TEST("pixels that come back after some were refused go up whole when their turn comes: what the last change said of where is not written over what was drawn before") {
    Frames frames;
    ResourceManager& r = frames.resources;
    const TextureAsset small = noise(TextureInternalFormat::RGBA8, 4, 4);
    // Some, each with its layer, and one more: changed together, a piece a frame, the last waits its turn.
    constexpr uint32_t BEFORE = 3;
    std::vector<TextureHandle> maps;
    for (uint32_t i = 0; i <= BEFORE; ++i) maps.push_back(r.add(TextureAsset(small), "test:map" + std::to_string(i)));
    frames.settle();
    const TextureHandle last = maps.back();
    REQUIRE(frames.isUp(last));
    r.edit(last).pixelData.resize(32);
    r.commit(last);
    frames.next();
    REQUIRE(countInLog("Texture 'test:map" + std::to_string(BEFORE) + "' cannot be uploaded") == 1);
    const TextureAsset other = noise(TextureInternalFormat::RGBA8, 4, 4, 9);
    r.edit(last).pixelData   = other.pixelData;
    for (uint32_t i = 0; i < BEFORE; ++i) r.commit(maps[i]);
    r.commit(last, GridRegion{0, 0, 0, 0});
    frames.pieces(BEFORE);
    REQUIRE(!frames.isUp(last));
    frames.pieces(1);
    REQUIRE(frames.isUp(last));
    const std::vector<uint32_t> held = levelsOf(frames.mirror->getTexture(last)->place()).front();
    CHECK(std::equal(held.begin(), held.end(), other.pixelData.begin(), other.pixelData.end()));
}

TEST("a texture still to go up ahead of need is not taken for one that will not load") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());

    // Boxes behind the eye, each with its own map of a band: they go up ahead of need, and a frame's share may put some off to the next.
    constexpr uint32_t SIDE = 512;
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    bool up = false;
    screen.play(UNDER_WAY + SLOWED, [&](int frame) {
        if (frame > UNDER_WAY) {
            up = screen.readiness().uploads == 0;
            if (up) screen.finish();
        }
        if (frame != UNDER_WAY) return;
        ResourceManager& r = screen.resources();
        const Shapes shapes(r);
        for (uint32_t i = 0; i < 4; ++i) {
            const std::string name = "test:painted" + std::to_string(i);
            MaterialAsset painted;
            painted.albedoTexture = texture(r, name + ":map", SIDE, TextureUsage::Color, white);
            const MaterialHandle look = r.add(std::move(painted), name);
            place(scene, shapes.cube, look, {static_cast<float>(i) * 2.0f, 0.5f, 20.0f});
        }
    }, 16);

    CHECK(up);
    CHECK(countInLog("cannot be uploaded") == 0);
}
