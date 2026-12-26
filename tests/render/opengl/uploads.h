#pragma once

// What the tests of uploads share: small assets, the asset mirror run a frame at a time, and what the graphics card holds, read back.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "render/opengl/gpu.h"

namespace Vkm::Test {

/// A texture of one color, @p side texels a side, with no chain.
Engine::TextureAsset solid(const std::array<uint8_t, 4>& color, uint32_t side = 4);

/// A texture whose texels all differ from their neighbors, and whose chain is built at upload.
Engine::TextureAsset noise(Engine::TextureInternalFormat format, uint32_t width, uint32_t height, uint32_t seed = 1);

/// A color texture of @p side texels a side, its red @p red as it is stored.
Engine::TextureAsset redMap(uint8_t red, uint32_t side);

/// A grid of @p squares a side, its lightmap coordinates spread over all but its first row, which holds no area there.
Engine::MeshAsset gridOf(uint32_t squares);

/// A material of layers, each with one of @p maps as its color.
Engine::MaterialHandle layeredOf(
    Engine::ResourceManager& resources,
    const std::vector<Engine::TextureHandle>& maps,
    const std::string& name
);

/// Give the texture @p handle the size and the texels of @p value, as a change of it in play does.
void changeTo(Engine::ResourceManager& resources, const Engine::TextureHandle& handle, Engine::TextureAsset value);

/**
 * @brief Counts what the driver is told to write into buffers and to copy between them, while it lives and watches.
 */
class Written {
    public:
        Written();
        ~Written();

        Written(const Written& other) = delete;
        Written& operator=(const Written& other) = delete;

        Written(Written && other) = delete;
        Written& operator=(Written && other) = delete;

    public:
        /// Count from zero, or stop counting.
        void watch(bool on);

        /// The bytes written from the program's memory.
        uint64_t fromCpu() const;

        /// The bytes copied from one buffer to another.
        uint64_t copied() const;

        /// The bytes of the largest write or copy.
        uint64_t largest() const;

        /// How many buffers were made.
        uint32_t made() const;
};

constexpr uint32_t LIMIT = 256;  ///< The most frames a test waits on work, so work that never ends fails rather than hangs.

/**
 * @brief An asset mirror on a graphics card of its own, run a frame at a time.
 *
 * Its clock stands still, so FrameWork counts every piece as free and a frame runs all its jobs.
 */
struct Frames {
    const Device                           device;
    Engine::ResourceManager                resources;
    std::optional<Engine::GLAssetPrograms> uploads;
    Engine::GLSpentTextures                spent;
    std::optional<Engine::GLAssetMirror>   mirror;
    Engine::RenderObjects                  objects;
    std::vector<Engine::MaterialHandle>    decals;           ///< The materials that the view's decals lay.
    Engine::FrameWork                      work;
    Engine::FrameLane                      lane;
    bool                                   covered = false;  ///< Whether the loading screen hides the frames.

    Frames();

    /// Put an object of @p mesh and @p look in the view.
    void show(const Engine::MeshHandle& mesh, const Engine::MaterialHandle& look);

    /// Start a frame, in which what the view draws is brought up to its assets.
    void sync();

    /// End a frame.
    void end();

    /// Run a whole frame, with every job that it has.
    void next();

    /// Run a frame that ends after @p count pieces of the uploads, and return the meter of each.
    std::vector<uint8_t> pieces(uint32_t count);

    /// Run a frame with every upload, which ends after @p count pieces of the fills.
    void fills(uint32_t count);

    /// Run up to @p count pieces of @p job.
    static void run(const Engine::FrameJob& job, uint32_t count);

    /// Run frames until nothing waits to go up.
    void settle();

    /// Run frames until everything out of use is freed.
    void letGo();

    template<typename Asset>
    bool isUp(const Engine::Handle<Asset>& handle) const {
        return mirror->isUploaded(handle, resources.get(handle).version());
    }

    /// Run frames until @p handle is up, and return how many it took.
    template<typename Asset>
    uint32_t untilUp(const Engine::Handle<Asset>& handle) {
        uint32_t frames = 0;
        while (!isUp(handle) && frames < LIMIT) {
            next();
            ++frames;
        }
        return frames;
    }
};

/// Run as many frames of @p pool as the graphics card may still read what went out of use.
template<typename Pool>
void letGo(Pool& pool) {
    for (uint32_t frame = 0; frame < Engine::RETIRE_FRAMES; ++frame) pool.endFrame();
}

/// The bytes of the buffers that the driver holds.
uint64_t bufferBytes();

/// The bytes of @p values.
template<typename Value>
std::vector<uint8_t> bytesOf(const std::vector<Value>& values) {
    const auto* at = reinterpret_cast<const uint8_t*>(values.data());
    return {at, at + values.size() * sizeof(Value)};
}

/// What @p put draws: the bytes of its @p vertices vertices, of what lies beside them (its lightmap coordinates or its bones), and of its indices.
std::array<std::vector<uint8_t>, 3> drawnOf(const Engine::GLMesh& put, size_t vertices);

/// The texels of each level of @p place, as bytes of four channels.
std::vector<std::vector<uint32_t>> levelsOf(const Engine::GLTexturePlace& place);

/// Where the texels of @p place differ from those of @p wanted, in words; empty when they are the same.
std::string apart(const Engine::GLTexturePlace& place, const Engine::GLTexturePlace& wanted);

/// The bytes that @p place holds, in the format and with the levels of @p params.
std::vector<uint8_t> pixelsOf(const Engine::GLTexturePlace& place, const Engine::TextureParams& params);

/// The array of the layers' colors that @p material draws with; 0 when it has none.
GLuint albedoArrayOf(const Engine::GLAssetMirror& mirror, const Engine::MaterialHandle& material);

/// The red of each layer of @p material, as the graphics card holds it.
std::array<uint32_t, Engine::MaterialAsset::MAX_LAYERS> layerReds(const Engine::GLAssetMirror& mirror, const Engine::MaterialHandle& material);

} // namespace Vkm::Test
