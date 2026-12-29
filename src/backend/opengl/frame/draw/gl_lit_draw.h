#pragma once

#include <cstdint>
#include <optional>

#include "core/render_mode.h"
#include "system/render/data/irradiance_volume_data.h"

namespace Vkm::OpenGL {
    class ShaderBase;
}

namespace Vkm::Engine {

class GLAssetMirror;
class GLDecalBins;
class GLWater;
class GLSnow;
class GLForwardPrograms;
class GLInstanceBatcher;
class GLIrradianceVolume;
class GLOcclusionCull;

/// What lies between the eye and a point, as the uniforms of shaders/opengl/include/fog.glsl.
struct FogInputs {
    bool                 fog = false;  ///< The froxel fog is bound.
    std::optional<float> air;          ///< The view depth the bound aerial perspective reaches; none for none.

    /// Tell @p program, which may read the fog alone, as the sky holds its own air.
    void set(Vkm::OpenGL::ShaderBase& program) const;
};

/// The light that comes from all around, as the uniforms of shaders/opengl/include/ambient.glsl.
struct AmbientInputs {
    bool                      ibl          = false;    ///< Lit by the bound irradiance and prefiltered cubes; off, by a flat ambient.
    float                     iblIntensity = 1.0f;     ///< What the sky's cubes are scaled by (SkySettings::intensity); the probes and the volume hold the sky as strong as it was when they were lit.
    const GLIrradianceVolume* volume       = nullptr;  ///< The volume whose light it takes where the volume covers it; null for none.
    IrradianceVolumeData      volumeBox{};             ///< Where volume lies, as GLIrradianceVolume::placed puts it.

    /// Tell @p program, and bind the volume.
    void set(Vkm::OpenGL::ShaderBase& program) const;
};

/**
 * @brief The forward programs' uniforms that no block or material carries, as a lit draw's caller decides them.
 *
 * The caller binds the textures they name.
 */
struct LitInputs {
    AmbientInputs      ambient;
    FogInputs          fog;
    bool               ao              = false;            ///< The bound GTAO saw what is drawn.
    bool               clusters        = false;            ///< Lit by the bound cluster grid's lights and probes; off, by every light and no probe.
    uint32_t           lightmapLayers  = 0;                ///< The layers a page takes of the bound lightmaps that a baked program reads; 0 for none.
    RenderMode         mode            = RenderMode::Lit;  ///< The debug view it shades for.
    bool               wire            = false;            ///< The Wireframe view's lines alone.
    bool               alphaToCoverage = false;            ///< A cutout's alpha goes to the samples' coverage.
    bool               sceneColor      = false;            ///< A transmissive surface refracts the bound copy of the scene.
    bool               decalLayers     = false;            ///< The surfaces take what the bound GLDecalLayers hold: the opaque bucket's.
    const GLDecalBins* decalCells      = nullptr;          ///< Else they lay the decals of these bound cells, with the programs built for them: the alpha-masked and transparent buckets'; null lays none.
};

/// The caller's programs and mirror, lent for the call.
struct LitDrawing {
    GLForwardPrograms&   programs;
    const GLAssetMirror& mirror;
};

/// How drawLit draws a call's runs, where its callers differ.
struct LitRuns {
    bool                   baked   = false;    ///< A static run reads the lightmaps: the frame's opaque bucket.
    const GLWater*         water   = nullptr;  ///< Draws a water run with the water program; null draws it as its material.
    bool                   grids   = false;    ///< Draws the water under waves after the runs, on its grids: the opaque bucket's call.
    const GLSnow*          snow    = nullptr;  ///< Draws the deep snow after them all: the opaque bucket's call.
    bool                   culled  = true;     ///< Back faces culled, but a double-sided material's; off, every face drawn.
    bool                   blended = false;    ///< Blended: a double-sided material culled too, its far side drawn first.
    const GLOcclusionCull* shown   = nullptr;  ///< The batch's occlusion cull while one runs; each draw submits what it shows.
};

/**
 * @brief Draw @p batch's runs lit, each with its forward program, its material and its maps bound.
 *
 * The caller binds the camera, lights, objects and palette blocks first.
 *
 * @param drawing What it draws through.
 * @param batch   The runs, as built; each draw one multi-draw.
 * @param inputs  What the caller decides for every program it binds.
 * @param runs    How the runs draw.
 */
void drawLit(
    const LitDrawing& drawing,
    const GLInstanceBatcher& batch,
    const LitInputs& inputs,
    const LitRuns& runs
);

} // namespace Vkm::Engine
