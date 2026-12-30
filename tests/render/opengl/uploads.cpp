#include "render/opengl/uploads.h"

#include <algorithm>
#include <utility>

#include "vkm_opengl/shader/shader_sources.h"

#include "asset/gl_texture_conversion.h"
#include "convention/gl_bindings.h"
#include "core/frame/arrival/loading_frame.h"
#include "gl_shader_constants.h"
#include "system/render/render_view.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

PFNGLNAMEDBUFFERSUBDATAPROC     g_subData = nullptr;
PFNGLCOPYNAMEDBUFFERSUBDATAPROC g_copy    = nullptr;
PFNGLCREATEBUFFERSPROC          g_create  = nullptr;

bool     g_watching = false;
uint64_t g_fromCpu  = 0;
uint64_t g_copied   = 0;
uint64_t g_largest  = 0;
uint32_t g_made     = 0;

void GLAPIENTRY subData(GLuint buffer, GLintptr offset, GLsizeiptr size, const void* data) {
    if (g_watching) {
        g_fromCpu += static_cast<uint64_t>(size);
        g_largest = std::max(g_largest, static_cast<uint64_t>(size));
    }
    g_subData(buffer, offset, size, data);
}

void GLAPIENTRY copy(GLuint from, GLuint to, GLintptr fromOffset, GLintptr toOffset, GLsizeiptr size) {
    if (g_watching) {
        g_copied += static_cast<uint64_t>(size);
        g_largest = std::max(g_largest, static_cast<uint64_t>(size));
    }
    g_copy(from, to, fromOffset, toOffset, size);
}

void GLAPIENTRY create(GLsizei count, GLuint* buffers) {
    if (g_watching) g_made += static_cast<uint32_t>(count);
    g_create(count, buffers);
}

FrameWork::TimePoint stillClock() { return {}; }

} // namespace

TextureAsset solid(const std::array<uint8_t, 4>& color, uint32_t side) {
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

TextureAsset noise(TextureInternalFormat format, uint32_t width, uint32_t height, uint32_t seed) {
    TextureAsset texture;
    texture.params.width          = width;
    texture.params.height         = height;
    texture.params.internalFormat = format;
    const size_t bytes = static_cast<size_t>(width) * height * channelsOf(format);
    for (size_t i = 0; i < bytes; ++i) texture.pixelData.push_back(static_cast<uint8_t>((i + seed) * 2654435761u >> 24));
    return texture;
}

TextureAsset redMap(uint8_t red, uint32_t side) {
    TextureAsset map = solid({red, 0, 0, 255}, side);
    map.params.internalFormat = TextureInternalFormat::SRGBA8;
    return map;
}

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

MaterialHandle layeredOf(ResourceManager& resources, const std::vector<TextureHandle>& maps, const std::string& name) {
    MaterialAsset ground;
    for (size_t i = 0; i < maps.size(); ++i) {
        MaterialAsset layer;
        layer.albedoTexture = maps[i];
        ground.layers[i]    = resources.add(std::move(layer), name + std::to_string(i));
    }
    return resources.add(std::move(ground), name);
}

void changeTo(ResourceManager& resources, const TextureHandle& handle, TextureAsset value) {
    TextureAsset& held = resources.edit(handle);
    held.params    = value.params;
    held.pixelData = std::move(value.pixelData);
    held.loading   = false;
    resources.commit(handle);
}

Written::Written() {
    g_subData = std::exchange(glad_glNamedBufferSubData, subData);
    g_copy    = std::exchange(glad_glCopyNamedBufferSubData, copy);
    g_create  = std::exchange(glad_glCreateBuffers, create);
}

Written::~Written() {
    glad_glNamedBufferSubData     = g_subData;
    glad_glCopyNamedBufferSubData = g_copy;
    glad_glCreateBuffers          = g_create;
    watch(false);
}

void Written::watch(bool on) {
    g_watching = on;
    g_fromCpu  = 0;
    g_copied   = 0;
    g_largest  = 0;
    g_made     = 0;
}

uint64_t Written::fromCpu() const { return g_fromCpu; }

uint64_t Written::copied() const { return g_copied; }

uint64_t Written::largest() const { return g_largest; }

uint32_t Written::made() const { return g_made; }

Frames::Frames() : work(&stillClock) {
    Vkm::OpenGL::setShaderSources(shaderSources());
    uploads.emplace();
    mirror.emplace(*uploads, spent);
    lane.add({spent, &GLSpentTextures::next, &GLSpentTextures::run}, 0, "Spent");
    lane.add(mirror->uploadsJob(), 2, "Uploads");
    lane.add(mirror->fillsJob(), 2, "Fills");
}

void Frames::show(const MeshHandle& mesh, const MaterialHandle& look) {
    const auto object = static_cast<uint32_t>(objects.visible.size());
    objects.draws.resize(object + 1);
    objects.draws[object].mesh     = mesh;
    objects.draws[object].material = look;
    objects.visible.push_back(object);
    objects.scene.push_back(object);
}

void Frames::sync() {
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

void Frames::end() {
    mirror->endFrame();
    spent.endFrame();
}

void Frames::next() {
    sync();
    work.run(lane);
    end();
}

std::vector<uint8_t> Frames::pieces(uint32_t count) {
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

void Frames::fills(uint32_t count) {
    sync();
    run({spent, &GLSpentTextures::next, &GLSpentTextures::run}, LIMIT);
    run(mirror->uploadsJob(), LIMIT);
    run(mirror->fillsJob(), count);
    end();
}

void Frames::run(const FrameJob& job, uint32_t count) {
    for (uint32_t piece = 0; piece < count && job.next(); ++piece) job.run(UINT64_MAX);
}

void Frames::settle() {
    for (uint32_t frame = 0; frame < LIMIT && (frame == 0 || mirror->deferred() > 0); ++frame) next();
}

void Frames::letGo() {
    for (uint32_t frame = 0; frame < LIMIT && (frame < RETIRE_FRAMES || spent.count() > 0); ++frame) next();
}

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

} // namespace Vkm::Test
