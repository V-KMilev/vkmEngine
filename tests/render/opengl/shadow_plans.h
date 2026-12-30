#pragma once

// Shadow plans as the tests build them, whether two draw alike, and what the tiles and the sun's layers show after many frames' plans.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "base/fnv1a.h"
#include "base/math/aabb.h"
#include "core/frame/camera_data.h"
#include "core/frame/render_objects.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/component/light/light.h"
#include "ecs/settings/environment.h"
#include "frame/light/gl_shadow_plan.h"
#include "io/project/render_settings.h"
#include "storage/light/gl_shadow_atlas.h"
#include "system/render/data/light_data.h"
#include "system/render/render_view.h"

#include "render/opengl/gpu.h"

namespace Vkm::Test {

/**
 * @brief A sun, a spot and a point light, from one eye: the view a plan of their shadows is built for.
 */
class Lit {
    public:
        static constexpr uint32_t TILE_RES = 512;  ///< The largest tile's edge in texels, unless a test asks for another.

    public:
        Lit() {
            standAt({0.0f, 6.0f, 14.0f});
            m_view.hasCamera      = true;
            m_view.viewportWidth  = WIDTH;
            m_view.viewportHeight = HEIGHT;
            m_view.settings       = &m_settings;
            m_view.environment    = &m_environment;

            Engine::LightData sun;
            sun.type           = Engine::LightType::Directional;
            sun.direction      = glm::normalize(glm::vec3(0.3f, -1.0f, 0.2f));
            sun.shadows        = Engine::LightShadows::Live;
            sun.shadowDistance = 40.0f;
            Engine::LightData spot;
            spot.type           = Engine::LightType::Spot;
            spot.entitySlot     = 1;
            spot.position       = glm::vec3(-4.0f, 12.0f, 0.0f);
            spot.direction      = glm::vec3(0.0f, -1.0f, 0.0f);
            spot.radius         = 30.0f;
            spot.outerConeAngle = glm::radians(40.0f);
            spot.shadows        = Engine::LightShadows::Live;
            Engine::LightData point;
            point.type          = Engine::LightType::Point;
            point.entitySlot    = 2;
            point.position      = glm::vec3(4.0f, 5.0f, 2.0f);
            point.radius        = 12.0f;
            point.shadows       = Engine::LightShadows::Live;
            m_view.lists.lights = {sun, spot, point};
        }

    public:
        /// Have the view show @p objects.
        void show(const Engine::RenderObjects& objects) { m_view.objects = &objects; }

        /// Put the eye at @p eye, looking at the world's middle.
        void standAt(const glm::vec3& eye) {
            m_view.camera = Engine::CameraData::from(
                glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 200.0f),
                eye
            );
        }

        /// Build @p plan for @p objects and finish its cull.
        void build(
            Engine::GLShadowPlan& plan,
            const Engine::RenderObjects& objects,
            const Engine::GLAssetMirror& mirror,
            uint32_t tileRes = TILE_RES
        ) {
            show(objects);
            plan.build(m_view, mirror, tileRes, m_view.weather.clouds.sunlight() > 0.0f);
            plan.finishCull();
        }

        /// The weather over them: none unless a test asks for some.
        Engine::WeatherData& weather() { return m_view.weather; }

        /// The view, of the objects last shown.
        const Engine::RenderView& view() const { return m_view; }

        /// The lights: the sun, the spot, the point light.
        std::vector<Engine::LightData>& lights() { return m_view.lists.lights; }

    private:
        Engine::RenderSettings m_settings;
        Engine::Environment    m_environment;
        Engine::RenderView     m_view;
};

/// Whether two batches draw the same casters in the same runs, under one signature.
inline bool same(const Engine::ShadowCasterBatch& a, const Engine::ShadowCasterBatch& b) {
    const auto alike = [](const Engine::ShadowRun& x, const Engine::ShadowRun& y) {
        return x.first == y.first && x.count == y.count && x.posed == y.posed;
    };
    return a.order == b.order && a.signature == b.signature
        && std::equal(a.runs.begin(), a.runs.end(), b.runs.begin(), b.runs.end(), alike);
}

/**
 * @brief Whether @p plan draws its tiles and cubes as @p other does.
 *
 * LayersShown compares the sun's layers, of which a plan draws only what changed.
 */
inline bool same(const Engine::GLShadowPlan& plan, const Engine::GLShadowPlan& other) {
    if (plan.jobs2D().size() != other.jobs2D().size()) return false;
    if (plan.jobsCube().size() != other.jobsCube().size()) return false;
    for (size_t j = 0; j < plan.jobs2D().size(); ++j) {
        if (!same(plan.batch2D(j), other.batch2D(j))) return false;
    }
    for (size_t j = 0; j < plan.jobsCube().size(); ++j) {
        for (uint32_t face = 0; face < 6; ++face) {
            if (!same(plan.batchCube(j, face), other.batchCube(j, face))) return false;
        }
    }
    return true;
}

/**
 * @brief What an object's shadow is made of: its mesh's copy, what cuts it, and where it stands.
 *
 * @param objects The frame's objects.
 * @param mirror  The copies of what they draw.
 * @param o       Which of them.
 * @param drawn   The mesh its shadow is drawn with.
 * @return A hash of them.
 */
inline uint64_t shadowOf(
    const Engine::RenderObjects& objects,
    const Engine::GLAssetMirror& mirror,
    uint32_t o,
    const Engine::MeshHandle& drawn
) {
    const Engine::GLMesh* mesh = mirror.getMesh(drawn);
    const Engine::GLMaterial* material = mirror.getMaterial(objects.draws[o].material);
    const uint64_t of[]     = {mesh ? mesh->uploadId() : 0, material ? material->cut() : 0};
    const uint64_t standing = Engine::fnv1a64Bytes(&objects.models[o], sizeof(objects.models[o]));
    return Engine::fnv1a64Words(of, 2, standing);
}

/**
 * @brief What each tile and cube face shows after the plans drawn so far.
 *
 * A tile whose signature matches what it shows is left as it is, as GLShadowPass does.
 */
class TilesShown {
    public:
        /**
         * @brief Draw what @p plan draws.
         *
         * @return Whether every tile left as it was shows what drawing it now would.
         */
        bool draw(
            const Engine::GLShadowPlan& plan,
            const Engine::RenderObjects& objects,
            const Engine::GLAssetMirror& mirror
        ) {
            bool right = true;
            const auto drawTile = [&](size_t tile, const Engine::ShadowCasterBatch& batch) {
                std::vector<uint64_t> shadows;
                for (const uint32_t o : batch.order) shadows.push_back(shadowOf(objects, mirror, o, objects.draws[o].mesh));
                std::sort(shadows.begin(), shadows.end());
                Shown& shown    = m_tiles[tile];
                const bool left = batch.signature != 0 && batch.signature == shown.signature;
                right = right && (!left || shown.shadows == shadows);
                shown = {batch.signature, std::move(shadows)};
            };
            for (size_t j = 0; j < plan.jobs2D().size(); ++j) drawTile(plan.jobs2D()[j].slot, plan.batch2D(j));
            for (size_t j = 0; j < plan.jobsCube().size(); ++j) {
                const size_t first = Engine::SHADOW_TILES_2D + plan.jobsCube()[j].slot * size_t{6};
                for (uint32_t face = 0; face < 6; ++face) drawTile(first + face, plan.batchCube(j, face));
            }
            return right;
        }

    private:
        struct Shown {
            uint64_t              signature = 0;
            std::vector<uint64_t> shadows;  ///< The casters drawn, by shadowOf(), sorted.
        };

        std::map<size_t, Shown> m_tiles;  ///< By 2D slot, then six faces a cube.
};

/**
 * @brief What each of the sun's layers and the open sky's shows after the plans drawn so far: at each texel of a lattice, the fixed casters over it, each as the box of the mesh its run draws.
 *
 * That box is the drawn copy's, which differs from the object's while a replaced mesh's copy is not yet up. For plans of Lit::TILE_RES.
 */
class LayersShown {
    public:
        /// Draw what @p plan draws of the layers in its frame.
        void draw(
            const Engine::GLShadowPlan& plan,
            const Engine::RenderObjects& objects,
            const Engine::GLAssetMirror& mirror
        ) {
            for (size_t j = 0; j < plan.layerJobs().size(); ++j) {
                const Engine::SunLayerJob& job = plan.layerJobs()[j];
                const Engine::ShadowCasterBatch& batch = plan.layerBatch(j);
                std::vector<std::pair<uint64_t, Engine::Math::AABB>> casters;
                for (const Engine::ShadowRun& run : batch.runs) {
                    const Engine::GLMesh* mesh = mirror.getMesh(run.mesh);
                    if (!mesh) continue;
                    for (uint32_t k = run.first; k < run.first + run.count; ++k) {
                        const uint32_t o = batch.order[k];
                        const Engine::Math::AABB box = Engine::Math::transform(objects.models[o], mesh->bounds());
                        casters.emplace_back(shadowOf(objects, mirror, o, run.mesh), Engine::Math::transform(job.lightVP, box));
                    }
                }
                for (uint32_t i = 0; i < SIDE * SIDE; ++i) drawTexel(m_layers[job.layer][i], i, job, casters);
            }
        }

        /**
         * @brief Whether each layer that @p fresh draws, a plan made from nothing, shows the same here.
         */
        bool showsAsDrawnNow(
            const Engine::GLShadowPlan& fresh,
            const Engine::RenderObjects& objects,
            const Engine::GLAssetMirror& mirror
        ) const {
            LayersShown now;
            now.draw(fresh, objects, mirror);
            const auto holds = [](const std::vector<uint64_t>& all, const std::vector<uint64_t>& some) {
                return std::includes(all.begin(), all.end(), some.begin(), some.end());
            };
            for (const Engine::SunLayerJob& job : fresh.layerJobs()) {
                for (uint32_t i = 0; i < SIDE * SIDE; ++i) {
                    const Texel& shown = m_layers[job.layer][i];
                    const Texel& wants = now.m_layers[job.layer][i];
                    if (!holds(shown.touching, wants.over) || !holds(wants.touching, shown.over)) return false;
                }
            }
            return true;
        }

    private:
        static constexpr uint32_t SIDE = 16;  ///< Texels of the lattice along a layer's edge.

        /// The casters at a texel, sorted.
        struct Texel {
            std::vector<uint64_t> over;      ///< Those surely over it, by more than rounding moves a box's side.
            std::vector<uint64_t> touching;  ///< Those and the ones no further than that from it.
        };

        /**
         * @brief Draw texel @p i of the lattice from @p casters, their boxes in the job's clip space, if @p job reaches it.
         *
         * It is cleared first where the job draws its whole rectangle or the texel is stale.
         */
        static void drawTexel(
            Texel& texel,
            uint32_t i,
            const Engine::SunLayerJob& job,
            const std::vector<std::pair<uint64_t, Engine::Math::AABB>>& casters
        ) {
            // The open sky's reaches far past what the tests place, so an eighth of its edge is looked at.
            const uint32_t edge = job.layer == Engine::OPEN_SKY_LAYER
                ? Engine::GLShadowAtlas::OPEN_SKY_RES / 8
                : Engine::GLShadowAtlas::sunLayerResolution(Lit::TILE_RES);
            const float apart = static_cast<float>(edge) / static_cast<float>(SIDE);
            const glm::vec2 size(job.rect.width, job.rect.height);
            const glm::vec2 corner(job.rect.x, job.rect.y);
            // A texel's middle, so that no rectangle's side runs through it.
            const glm::vec2 place = glm::vec2(i % SIDE, i / SIDE) * apart + 0.5f;
            const glm::vec2 at    = (place - corner) / size * 2.0f - 1.0f;
            if (glm::any(glm::greaterThan(glm::abs(at), glm::vec2(1.0f)))) return;

            const bool stale = std::any_of(job.stale.begin(), job.stale.end(), [&](const Engine::SunLayerRect& clear) {
                return place.x > float(clear.x) && place.x < float(clear.x + clear.width)
                    && place.y > float(clear.y) && place.y < float(clear.y + clear.height);
            });
            if (stale || job.stale.empty()) texel = {};
            const auto add = [](std::vector<uint64_t>& to, uint64_t shadow) {
                const auto found = std::lower_bound(to.begin(), to.end(), shadow);
                if (found == to.end() || *found != shadow) to.insert(found, shadow);
            };
            const glm::vec2 quarter = 0.5f / size;  // of a texel
            const auto lies = [&](const Engine::Math::AABB& box, const glm::vec2& grown) {
                return glm::all(glm::lessThanEqual(glm::vec2(box.min) - grown, at))
                    && glm::all(glm::greaterThanEqual(glm::vec2(box.max) + grown, at));
            };
            for (const auto& [shadow, box] : casters) {
                if (lies(box, -quarter)) add(texel.over, shadow);
                if (lies(box, quarter)) add(texel.touching, shadow);
            }
        }

    private:
        std::array<std::array<Texel, SIDE * SIDE>, Engine::NUM_CASCADES + 1> m_layers;
};

} // namespace Vkm::Test
