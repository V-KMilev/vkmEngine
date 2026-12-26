#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "core/frame/camera_data.h"
#include "system/render/data/light_data.h"
#include "system/render/data/probe_data.h"
#include "core/frame/render_objects.h"
#include "system/render/data/decal_data.h"
#include "system/render/data/outline_data.h"
#include "ecs/component/effect/particle_emitter.h"
#include "system/render/data/particle_data.h"
#include "system/render/data/irradiance_volume_data.h"
#include "core/frame/water/wave_frame.h"
#include "core/frame/weather/weather_data.h"
#include "io/project/render_settings.h"
#include "core/host_chrome.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/splash_frame.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

class ArrivalStages;
class DecalTable;
class FrameWork;
class Scene;
struct DebugLine;
struct Environment;
struct FrameProducts;
struct UIDrawData;

/// What the backend draws of a frame's DebugDraw (RenderView::debug).
struct DebugFrame {
    const std::vector<DebugLine>* lines      = nullptr;  ///< Borrowed; null or empty draws nothing
    float                         pointScale = 1.0f;     ///< Pixels a point: the display's density by the host's scale
};

/**
 * @brief The backend-agnostic view of the frame handed to RenderBackend::render.
 *
 * The whole engine-to-backend contract besides the asset graph. build() refills it each frame: what it gathers from the scene it owns, in @ref lists, and the frame's products it borrows, valid until the next build(). RenderSystem sets the rest.
 *
 * A member added here fails the build at the renderer's asset sync, which names every member, to ask whether it holds an asset handle.
 */
struct RenderView {
    /// What build() gathers through the camera: emptied, not left stale, without one.
    struct SceneLists {
        static constexpr size_t PARTICLE_BLENDS = static_cast<size_t>(ParticleBlend::Count);

        std::vector<LightData>   lights;    ///< Those that are not hidden, in world space; Config::MAX_LIGHTS at the most.
        std::optional<uint32_t>  keyIndex;  ///< The key light's index in `lights` (findKeyLight); none when the scene has none.
        std::vector<ProbeData>   probes;
        DecalSet                 decals;    ///< The scene's, as the DecalTable build() was given keeps them; the backend draws those the camera sees.
        std::vector<OutlineData> outlines;  ///< Every enabled Outline whose mesh the eye sees.

        std::array<ParticleLists, PARTICLE_BLENDS> particles;    ///< By ParticleBlend (particlesOf()), unsorted: the backend orders those that need it.
        std::vector<StripPoint>                    stripPoints;  ///< Every strip's points, a strip's together.

        std::vector<TextureHandle> particleTextures;  ///< What they show, by ParticleData::params.z or ParticleStrip::texture, less one, and an alpha billboard's normal map by ParticleData::uvNext.w.

        std::optional<IrradianceVolumeData> irradianceVolume;  ///< The scene's baked-GI volume, findIrradianceVolume's pick; none when it has none.

        WaveFrame waves{};  ///< The scene's waves at the frame's moment (WaterData::waves); still with no water.

        const std::vector<glm::mat4>* skinMatrices = nullptr;  ///< The frame's bone palettes (PoseBuffer::palette()), borrowed: one flat buffer an object indexes by `skinFirst`. Null on a frame that posed nothing.

        /// The scene's key light among `lights`, or null when it has none.
        const LightData* keyLight() const { return keyIndex ? &lights[*keyIndex] : nullptr; }

        /// The particles of @p blend.
        ParticleLists&       particlesOf(ParticleBlend blend)       { return particles[static_cast<size_t>(blend)]; }
        const ParticleLists& particlesOf(ParticleBlend blend) const { return particles[static_cast<size_t>(blend)]; }

        /// Empties every list, keeping its memory: what a frame with no camera hands on.
        void clear();
    };

    uint32_t viewportX      = 0;  ///< Viewport rect within the backbuffer, top-left origin (surfaceHeight flips it).
    uint32_t viewportY      = 0;
    uint32_t viewportWidth  = 0;
    uint32_t viewportHeight = 0;
    uint32_t surfaceWidth   = 0;  ///< Full backbuffer width.
    uint32_t surfaceHeight  = 0;  ///< Full backbuffer height.

    float frameSeconds = 0.0f;  ///< Wall-clock seconds since the last frame, paused or not, for auto-exposure.

    FrameWork* work = nullptr;  ///< The frame's work ahead of need, which the backend runs its lane against. Null where none runs, as in a test's view.

    double worldSeconds = 0.0;  ///< The world's clock (NetSession::worldTime), which a flickering light wavers by.

    ArrivalStages* arrival = nullptr;  ///< The stages of the world coming up behind the loading screen; the backend brings on those from Uploads to Captures. Null when no world comes up behind the screen.

    CameraData camera;             ///< The view Visibility culled for: the scene's camera or a host's.
    bool       hasCamera = false;  ///< Whether a camera resolved this frame. Without one @ref lists is empty and `objects` lists nothing; that says nothing of the scene, so a backend keeps its captures.

    const RenderObjects* objects = nullptr;  ///< Every object the frame can draw, and the lists of which each reader draws. Borrowed from Visibility; never null once build() has run.

    SceneLists lists;  ///< The lights, probes, decals, particles, volume and waves the camera is given.

    const RenderSettings* settings    = nullptr;  ///< What the frame is drawn with (Graphics::drawnWith); set by RenderSystem, never null in a frame a backend draws.
    HostChrome::Display   display;                ///< What the host has it display: a debug view, the grid.
    WeatherData           weather;                ///< The scene's, as it is at the frame's moment; still air until WeatherSystem has run.
    const Environment*    environment = nullptr;  ///< The scene's: its sky, night sky and fog. Never null once build() has run.
    TextureHandle         skyImage;               ///< The image the sky names (SkySettings::hdrPath), as the frame's graph holds it; none for none.
    TextureHandle         grading;                ///< The grading strip (RenderSettings::gradingLut), as the frame's graph holds it; none for none.
    const UIDrawData*     ui          = nullptr;  ///< Borrowed; null when the UISystem has not run.
    const SplashFrame*    splash      = nullptr;  ///< SplashSystem's startup logo; null where it does not run.
    const UIDrawData*     cover       = nullptr;  ///< The loading screen's draw list, its steps and words; borrowed, null for none.
    const LoadingFrame*   loading     = nullptr;  ///< The loading screen's fade, backdrop and pictures, LoadingSystem's; null where none runs.
    DebugFrame            debug;                  ///< DebugDraw's lines this frame, drawn over the scene through the camera.

    uint64_t worldEpoch = 0;  ///< Scene::epoch() at build time. A replaced world reuses entity slots, so a backend's baked captures need it to tell a gone scene's.

    public:
        /**
         * @brief Refills the view for the current frame.
         *
         * With no active camera @ref lists is emptied; the UI, the cover, the splash and the loading screen still pass through.
         *
         * @param scene    Scene the lights, probes, decals, emitters, volume and waves are gathered from.
         * @param products The frame's products, Visibility published; each null where its producer did not run. No pose draws bind poses.
         * @param decals   The scene's decals. The caller keeps them between frames, so that a decal redoes its record only when it changes.
         */
        void build(const Scene& scene, const FrameProducts& products, DecalTable& decals);

        /// Whether the splash shows this frame.
        bool splashShows() const { return splash && splash->isShowing(); }

        /// Whether the loading screen draws: it shows, and no splash does.
        bool loadingShows() const { return loading && loading->isShowing() && !splashShows(); }

        /// Whether the loading screen hides the whole frame, as SceneChange::covered() says.
        bool loadingCovers() const { return loading && loading->covers(); }

        /// The scene's width in pixels: the viewport's at settings.renderScale.
        uint32_t sceneWidth() const { return settings->sceneExtent(viewportWidth); }

        /// The scene's height in pixels: the viewport's at settings.renderScale.
        uint32_t sceneHeight() const { return settings->sceneExtent(viewportHeight); }
};

} // namespace Vkm::Engine
