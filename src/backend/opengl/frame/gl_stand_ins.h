#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/arrival/render_readiness.h"
#include "core/frame/render_objects.h"
#include "core/frame_job.h"
#include "ecs/settings/environment.h"
#include "io/project/render_settings.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_plan.h"
#include "storage/light/gl_lightmaps.h"

namespace Vkm::Engine {

/**
 * @brief The backend's own small world, drawn through every pass behind the loading cover once a run, so that no frame of play pays a program's first draw.
 *
 * It is held only while a round is drawn: the round's first slice makes it and drawn() lets go of it after the last (docs/render/gpu-memory.md).
 */
class GLStandIns {
    public:
        /// The bakes whose programs an item runs through their owners, a bit each.
        enum Bakes : uint8_t {
            NO_BAKES  = 0,
            LIGHTMAPS = 1u << 0u,  ///< GLLightmapBaker::warm(), its receivers the slice's objects.
            VOLUME    = 1u << 1u,  ///< GLIrradianceBaker::warm(), the slice's objects captured.
            PROBE     = 1u << 2u,  ///< GLProbeManager::warm().
            SKY       = 1u << 3u,  ///< GLSky::warm(): a procedural sky and one of an image.
        };

    public:
        /**
         * @brief Make nothing yet: the first slice() makes the stand-ins.
         *
         * @param programs The backend's upload programs; outlives this.
         * @param spent    The backend's textures out of use; outlives this.
         */
        GLStandIns(GLAssetPrograms& programs, GLSpentTextures& spent);
        ~GLStandIns();

        GLStandIns(const GLStandIns& other) = delete;
        GLStandIns& operator=(const GLStandIns& other) = delete;

        GLStandIns(GLStandIns && other) = delete;
        GLStandIns& operator=(GLStandIns && other) = delete;

    public:
        /**
         * @brief Say whether any round is drawn, as each is at first.
         *
         * For tests: a software driver takes minutes for what a card draws in a moment.
         *
         * @param drawn False leaves out every round still to come.
         */
        void setDrawn(bool drawn) { m_drawn = drawn; }

        /// Whether an item is still to draw under @p settings.
        bool due(const RenderSettings& settings) const { return roundFor(settings) != 0; }

        /**
         * @brief The number of the round that draws the items under @p settings: the one under way, or the next.
         *
         * @param settings The frame's.
         * @return Its number; 0 where every item is drawn under them, or none ever is (setDrawn()).
         */
        uint64_t roundFor(const RenderSettings& settings) const;

        /**
         * @brief The items left until round @p round ends, with those of the round before it while that is under way.
         *
         * @param round    What roundFor() answered.
         * @param settings The frame's.
         * @return 0 once it ended, or once every item is drawn under @p settings.
         */
        uint32_t left(uint64_t round, const RenderSettings& settings) const;

        /**
         * @brief The next slice under @p settings, as a piece of the StandIns job: one item at the least, in the meter of its kind (the passes', the water's or the bakes').
         *
         * @param settings The frame's.
         * @return None once every item is drawn.
         */
        std::optional<FrameJob::Piece> next(const RenderSettings& settings) const;

        /**
         * @brief Lay the next slice, the next @p count items or those left of their kind, and the frame that draws them (view()).
         *
         * @param frame Read for its sizes, its clock and, as a round begins, its settings; never its world.
         * @param count How many items, one at the least.
         * @return The items laid: none once every one is drawn, or when the stand-ins did not load.
         */
        size_t slice(const RenderView& frame, size_t count);

        /// The frame that draws the last slice, under the stand-ins' own camera; valid until the next slice() or drawn().
        const RenderView& view() const { return m_view; }

        /// Says the last slice was drawn and its bakes ran: the world is let go of once that slice ended its round.
        void drawn();

        /// The slice's objects, as indices into the frame's objects.
        const std::vector<uint32_t>& listed() const { return m_view.objects->visible; }

        /// The bakes the slice runs once its passes drew it.
        uint8_t bakes() const { return m_bakes; }

        // The world's parts, from a slice() that laid items until drawn().
        GLAssetMirror&  mirror()    { return m_world->mirror; }
        GLObjectBuffer& objects()   { return m_world->objectBuffer; }
        GLShadowPlan&   plan()      { return m_world->plan; }
        GLLightmaps&    lightmaps() { return m_world->lightmaps; }

        /// The items drawn of those owed under @p settings.
        RenderReadiness progress(const RenderSettings& settings) const;

    private:
        /**
         * @brief @p settings with each field put to its default that only sets a uniform, a sampler or a target's size.
         *
         * A new setting is part of the shape until it is listed here.
         */
        static RenderSettings shapeOf(const RenderSettings& settings);

        /// Whether a round is begun and not drawn to its last item.
        bool underWay() const { return m_rounds > 0 && m_next < roundItems(); }

        /// How many items a round draws: all the first time, then all but the bakes'.
        size_t roundItems() const;

        /// Load the assets into m_world and lay the objects and lights; false, said once a round, when an asset does not load.
        bool make();

        /// Lay items [@p from, @p to) into the frame's objects and lists.
        void lay(size_t from, size_t to);

    private:
        /// What holds memory: the assets and their GPU copies.
        struct World {
            World(GLAssetPrograms& programs, GLSpentTextures& spent) : mirror(programs, spent) {}

            ResourceManager resources;  ///< Its own graph, not the project's.
            GLAssetMirror   mirror;
            GLObjectBuffer  objectBuffer;
            GLShadowPlan    plan;
            GLLightmaps     lightmaps;  ///< Empty: no stand-in is lightmapped.
        };

    private:
        GLAssetPrograms&       m_programs;
        GLSpentTextures&       m_spent;
        std::unique_ptr<World> m_world;  ///< While a round is drawn.

        RenderObjects               m_objects;
        Environment                 m_environment;     ///< The waves, sky and fog the items are drawn under.
        WaveFrame                   m_wind;            ///< The waves at rest, for the items drawn under waves.
        std::vector<glm::mat4>      m_palette;         ///< One bone, at rest.
        std::vector<LightData>      m_lights;          ///< Lit in every slice, so each item draws its shadows.
        std::vector<DecalData>      m_decals;
        std::vector<MaterialHandle> m_decalMaterials;  ///< What m_decals lays.
        DecalSet                    m_decalSet;        ///< m_decals as the slices with a decal lay it.
        std::vector<OutlineData>    m_outlines;
        RenderView                  m_view;

        RenderSettings m_settings;           ///< What the last round begun is drawn under.
        uint64_t       m_rounds = 0;         ///< The rounds begun.
        size_t         m_next   = 0;         ///< The first item the last of them has not drawn.
        uint8_t        m_bakes  = NO_BAKES;
        bool           m_baked  = false;     ///< Whether the bakes' items were drawn.
        bool           m_whole  = false;     ///< Whether make() made everything an item draws.
        bool           m_drawn  = true;      ///< False leaves every round out (setDrawn()).
};

} // namespace Vkm::Engine
