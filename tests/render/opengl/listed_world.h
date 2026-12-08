#pragma once

// A world's objects made by hand as the cull hands them over, and their assets put up on the GPU with no frame drawn.

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/shader/shader_sources.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "core/frame/render_objects.h"
#include "core/frame_job.h"
#include "gl_shader_constants.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

#include "harness/projects.h"

namespace Vkm::Test {

/// The device, with the shaders' sources set before any program is made.
struct Gpu {
    Device device;

    Gpu() { Vkm::OpenGL::setShaderSources(Engine::shaderSources()); }
};

/// Put up all of @p resources not yet up as it is now, as a frame with nothing in view does.
inline void raise(Engine::GLAssetMirror& mirror, const Engine::ResourceManager& resources) {
    mirror.sync(Engine::RenderView{}, resources);
    for (Engine::FrameJob* job : {&mirror.uploadsJob(), &mirror.fillsJob()}) {
        while (job->next()) job->run(UINT64_MAX);
    }
    mirror.endFrame();
}

/// What objects are drawn from, on the GPU: two meshes and a skinned one, a solid material and two that cut their casters' shadow.
struct Stage : Gpu {
    Engine::GLAssetPrograms uploads;
    Engine::GLSpentTextures spent;
    Engine::GLAssetMirror   mirror{uploads, spent};
    Engine::ResourceManager resources;

    Shapes                 shapes{resources};
    Engine::MaterialHandle solid = material(resources, "test:solid", glm::vec3(0.5f));
    Engine::MaterialHandle leaf  = cut("test:leaf");
    Engine::MaterialHandle frond = cut("test:frond");
    Engine::MeshHandle     walker;

    Stage() {
        Engine::MeshAsset skinned = engineShape(Engine::EngineShapes::CUBE);
        skinned.skin.assign(skinned.vertices.size(), Engine::SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
        walker = resources.add(std::move(skinned), "test:walker");
        raise(mirror, resources);
    }

    /// A material its alpha cuts, by @p map if there is one.
    Engine::MaterialHandle cut(const std::string& name, const Engine::TextureHandle& map = {}) {
        Engine::MaterialAsset made;
        made.type          = Engine::MaterialType::AlphaMask;
        made.albedoTexture = map;
        return resources.add(std::move(made), name);
    }

    /// Edit @p asset as @p change says, and put it up again.
    template <typename Handle, typename Change>
    void edit(const Handle& asset, const Change& change) {
        change(resources.edit(asset));
        resources.commit(asset);
        raise(mirror, resources);
    }

    /// Put @p asset up again as it is.
    template <typename Handle>
    void upload(const Handle& asset) {
        edit(asset, [](auto&) {});
    }
};

/// An object as a test asks for it.
struct Listed {
    Engine::MeshHandle     mesh;
    Engine::MaterialHandle material;

    bool fixed     = false;
    bool casts     = true;
    bool viewmodel = false;
};

/**
 * @brief A world's objects as the cull hands them over, a frame at a time: casters first, the fixed ones first among them, every viewmodel in view, and what a frame changed named by the test.
 *
 * fixedSerial moves on the frame after a fixed object changed in more than the level it draws, as the cull moves it.
 */
class ListedWorld {
    public:
        explicit ListedWorld(uint32_t count = 0, const Listed& each = {}) {
            for (uint32_t o = 0; o < count; ++o) add(each);
            objects.serial      = 1;
            objects.fixedSerial = 1;
            m_fixedChanged      = false;
        }

        /**
         * @brief Add an object last, its box 4 m across, at its own place on a 16 x 16 grid.
         *
         * @return Its index.
         */
        uint32_t add(const Listed& made) {
            const auto o = static_cast<uint32_t>(m_casts.size());
            resize(o + 1);
            objects.keys[o] = ++m_keys;
            set(o, made);
            move(o, {static_cast<float>(o % 16) - 8.0f, 0.0f, static_cast<float>(o / 16 % 16) - 8.0f});
            list();
            return o;
        }

        /// Object @p o drawn as @p made, where it stands.
        void set(uint32_t o, const Listed& made) {
            m_fixedChanged             = m_fixedChanged || made.fixed || objects.draws[o].fixed;
            objects.draws[o].mesh      = made.mesh;
            objects.draws[o].material  = made.material;
            objects.draws[o].fixed     = made.fixed;
            objects.draws[o].viewmodel = made.viewmodel;
            objects.bases[o]           = made.mesh;
            m_casts[o]                 = made.casts;
            objects.levels[o].clear();
        }

        /// Object @p o given coarser levels, near to far, as the cull writes an LOD's.
        void giveLevels(uint32_t o, std::vector<Engine::ObjectLevel> levels) { objects.levels[o] = std::move(levels); }

        /// Object @p o drawn at another level of detail than the mesh it was given, its box the same.
        void drawLevel(uint32_t o, const Engine::MeshHandle& level) { objects.draws[o].mesh = level; }

        /// Stand object @p o at @p to, its box reaching @p half each way, scaled so that an engine shape a meter across fills it.
        void move(uint32_t o, const glm::vec3& to, float half = 2.0f) {
            m_fixedChanged    = m_fixedChanged || objects.draws[o].fixed;
            objects.models[o] = glm::scale(glm::translate(glm::mat4(1.0f), to), glm::vec3(2.0f * half));
            objects.bounds[o] = {to - glm::vec3(half), to + glm::vec3(half)};
        }

        void removeLast() {
            const size_t left = m_casts.size() - 1;
            m_fixedChanged = m_fixedChanged || objects.draws[left].fixed;
            resize(left);
        }

        /// The next frame: @p remade the objects it changed other than by moving, @p moved those that only moved, each sorted.
        void next(std::vector<uint32_t> remade = {}, const std::vector<uint32_t>& moved = {}) {
            ++objects.serial;
            if (std::exchange(m_fixedChanged, false)) ++objects.fixedSerial;
            objects.allChanged = false;
            objects.changed.clear();
            std::merge(
                remade.begin(),
                remade.end(),
                moved.begin(),
                moved.end(),
                std::back_inserter(objects.changed)
            );
            objects.remade = std::move(remade);
            list();
        }

    public:
        Engine::RenderObjects objects;

    private:
        void resize(size_t count) {
            m_casts.resize(count);
            objects.draws.resize(count);
            objects.models.resize(count);
            objects.bounds.resize(count);
            objects.skinFirst.resize(count);
            objects.keys.resize(count);
            objects.bases.resize(count);
            objects.levels.resize(count);
            objects.fades.resize(count);
        }

        void list() {
            objects.scene.clear();
            objects.viewmodels.clear();
            objects.viewmodelCasters.clear();
            const auto listThose = [&](bool casts, bool fixed) {
                for (uint32_t o = 0; o < m_casts.size(); ++o) {
                    const Engine::ObjectDraw& draw = objects.draws[o];
                    if (draw.viewmodel || m_casts[o] != casts || draw.fixed != fixed) continue;
                    objects.scene.push_back(o);
                }
            };
            listThose(true, true);
            objects.fixedCasterCount = static_cast<uint32_t>(objects.scene.size());
            listThose(true, false);
            objects.casterCount = static_cast<uint32_t>(objects.scene.size());
            for (uint32_t o = 0; o < m_casts.size(); ++o) {
                const bool viewmodel = objects.draws[o].viewmodel;
                if (!m_casts[o] && !viewmodel) objects.scene.push_back(o);
                if (viewmodel) objects.viewmodels.push_back(o);
                if (m_casts[o] && viewmodel) objects.viewmodelCasters.push_back(o);
            }
            if (objects.viewmodels.empty()) return;
            const auto movers = objects.scene.begin() + objects.fixedCasterCount;
            const auto end    = objects.scene.begin() + objects.casterCount;
            objects.viewmodelCasters.insert(objects.viewmodelCasters.end(), movers, end);
        }

    private:
        std::vector<bool> m_casts;
        uint64_t          m_keys         = 0;
        bool              m_fixedChanged = false;
};

} // namespace Vkm::Test
