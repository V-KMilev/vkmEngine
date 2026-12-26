// The maps of a material's layers and of the decals, in the arrays that they are drawn from.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_material.h"
#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "gl_shader_constants.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"
#include "render/opengl/uploads.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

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
