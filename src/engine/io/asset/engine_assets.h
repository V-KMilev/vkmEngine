#pragma once

#include <array>
#include <string>
#include <string_view>

#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

/// Which program reads one of the engine's files.
enum class EngineReader {
    Game,    ///< The runtime reads it, so every package carries it.
    Editor,  ///< No package carries it.
};

/**
 * @brief One of the engine's own images: its name in the engine's folder (AssetFolder::engine), how it is read, and which program reads it.
 */
struct EngineImage {
    std::string_view name;
    TextureUsage     usage;
    EngineReader     reader;

    /// How the image is read.
    TextureUse use() const { return {usage, {}}; }
};

/**
 * @brief The engine's own images, which the build of the engine cooks (`vkm_cook --engine`).
 *
 * Read them with readEngineImage().
 */
namespace EngineImages {

inline constexpr EngineImage BRDF_TABLE      {"assets/engine/brdf_dfg.png", TextureUsage::Data, EngineReader::Game};                         ///< The table of the split-sum approximation, by the cosine of the view angle (x) and the roughness (y): the scale and the bias for the prefiltered light, and the albedo of the sheen.
inline constexpr EngineImage MISSING         {"assets/engine/missing.png", TextureUsage::Color, EngineReader::Game};                         ///< The checker that is drawn where a texture is missing.
inline constexpr EngineImage LOGO            {"assets/engine/logo/vkm_engine_logo_mono.png", TextureUsage::Color, EngineReader::Game};       ///< The engine's logo: the splash's ident, and the loading screen's mark.
inline constexpr EngineImage IDENT_SHAPE     {"assets/engine/logo/vkm_engine_logo_mono_shape.png", TextureUsage::Data, EngineReader::Game};  ///< How far each texel is from the edge of LOGO, in heights of the logo: gray inside it, alpha outside.
inline constexpr EngineImage IDENT_GLOW      {"assets/engine/logo/vkm_engine_logo_mono_glow.png", TextureUsage::Data, EngineReader::Game};   ///< The coverage of LOGO, blurred past its edges: gray with a narrow blur, alpha with a wide one.
inline constexpr EngineImage IDENT_CAPTION   {"assets/engine/logo/vkm_engine_notice.png", TextureUsage::Color, EngineReader::Game};          ///< The line of text under LOGO.
inline constexpr EngineImage STUDIO          {"assets/engine/editor/studio.hdr", TextureUsage::Data, EngineReader::Editor};                  ///< The room that lights the editor's previews, as an equirectangular image.
inline constexpr EngineImage EDITOR_MARK     {"assets/engine/logo/vkm_engine_mark.png", TextureUsage::Data, EngineReader::Editor};
inline constexpr EngineImage NEUTRAL_GRADING {"assets/grading/neutral.png", TextureUsage::Table, EngineReader::Editor};                      ///< The grading strip that changes nothing. Render Settings copies it into a project.

// What the effects of Create draw with (EngineDefaults::effect). They are copied into a project with the effect.
inline constexpr EngineImage EFFECT_FLAMES             {"assets/effects/flames.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_FIREBALL           {"assets/effects/fireball.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_SMOKE              {"assets/effects/smoke.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_SMOKE_NORMAL       {"assets/effects/smoke_normal.png", TextureUsage::Normal, EngineReader::Editor};
inline constexpr EngineImage EFFECT_BLAST_SMOKE        {"assets/effects/blast_smoke.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_BLAST_SMOKE_NORMAL {"assets/effects/blast_smoke_normal.png", TextureUsage::Normal, EngineReader::Editor};
inline constexpr EngineImage EFFECT_DEBRIS             {"assets/effects/debris.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_SCORCH             {"assets/effects/scorch.png", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_WOOD               {"assets/effects/fire.glb:img0", TextureUsage::Color, EngineReader::Editor};
inline constexpr EngineImage EFFECT_WOOD_NORMAL        {"assets/effects/fire.glb:img1", TextureUsage::Normal, EngineReader::Editor};
inline constexpr EngineImage EFFECT_WOOD_GLOW          {"assets/effects/fire.glb:img2", TextureUsage::Color, EngineReader::Editor};

/// Every image above, for the build of the engine to cook.
inline constexpr std::array ALL = {
    BRDF_TABLE, MISSING, LOGO, IDENT_SHAPE, IDENT_GLOW, IDENT_CAPTION, STUDIO, EDITOR_MARK, NEUTRAL_GRADING,
    EFFECT_FLAMES, EFFECT_FIREBALL, EFFECT_SMOKE, EFFECT_SMOKE_NORMAL, EFFECT_BLAST_SMOKE, EFFECT_BLAST_SMOKE_NORMAL, EFFECT_DEBRIS, EFFECT_SCORCH,
    EFFECT_WOOD, EFFECT_WOOD_NORMAL, EFFECT_WOOD_GLOW,
};

} // namespace EngineImages

inline constexpr const char* ENGINE_FONTS           = "assets/engine/fonts";                     ///< The folder of the fonts, the editor's among them.
inline constexpr const char* ENGINE_UI_FONT         = "assets/engine/fonts/Roboto-Medium.ttf";   ///< A UIText that names no font is drawn in it.
inline constexpr const char* ENGINE_UI_FONT_LICENSE = "assets/engine/fonts/Roboto-LICENSE.txt";  ///< Goes into every package with the font.
inline constexpr const char* ENGINE_ICON            = "assets/engine/logo/vkm_engine_icon.png";  ///< A window's icon when the project names none (Project::icon). Read as a PNG, not cooked.

/// The recordings of the weather, which every package carries (WeatherSounds, FootstepSystem).
namespace EngineSounds {

inline constexpr const char* RAIN      = "assets/engine/weather/rain.flac";       ///< Single drops.
inline constexpr const char* DOWNPOUR  = "assets/engine/weather/downpour.flac";   ///< So many drops that they are one roar.
inline constexpr const char* RAIN_ROOF = "assets/engine/weather/rain_roof.flac";  ///< On a roof, heard from under it.
inline constexpr const char* WIND      = "assets/engine/weather/wind.flac";

/// Those that begin again without a seam.
inline constexpr std::array LOOPS = {RAIN, DOWNPOUR, RAIN_ROOF, WIND};

/// Each bangs.
inline constexpr std::array THUNDER_NEAR = {
    "assets/engine/weather/thunder_near_1.flac",
    "assets/engine/weather/thunder_near_2.flac",
};

/// Each rumbles.
inline constexpr std::array THUNDER_FAR = {
    "assets/engine/weather/thunder_far_1.flac",
    "assets/engine/weather/thunder_far_2.flac",
    "assets/engine/weather/thunder_far_3.flac",
    "assets/engine/weather/thunder_far_4.flac",
};

inline constexpr std::array STEPS_SNOW = {
    "assets/engine/weather/step_snow_1.flac",
    "assets/engine/weather/step_snow_2.flac",
    "assets/engine/weather/step_snow_3.flac",
    "assets/engine/weather/step_snow_4.flac",
};

} // namespace EngineSounds

/**
 * @brief The engine's shapes.
 *
 * Each is a model file with one mesh, named AssetName::mesh(file, 0). The editor copies one into the project that uses it, so no package carries these.
 */
namespace EngineShapes {

inline constexpr const char* CUBE     = "assets/meshes/cube.glb";
inline constexpr const char* SPHERE   = "assets/meshes/sphere.glb";
inline constexpr const char* PLANE    = "assets/meshes/plane.glb";
inline constexpr const char* CONE     = "assets/meshes/cone.glb";
inline constexpr const char* PYRAMID  = "assets/meshes/pyramid.glb";
inline constexpr const char* TRIANGLE = "assets/meshes/triangle.glb";
inline constexpr const char* CYLINDER = "assets/meshes/cylinder.glb";
inline constexpr const char* POOL     = "assets/meshes/pool.glb";  ///< The surface of a still pool. Water's Flow runs along its +U.

} // namespace EngineShapes

/// The assets that the renderer draws as stand-ins (docs/render/arrival.md, "The stand-ins").
namespace EngineStandIns {

inline constexpr const char* MODEL  = "assets/engine/stand_ins/cubes.glb";
inline constexpr int         MESHES = 2;  ///< In MODEL: the cube, then the same cube skinned to one bone.

/// A plain material and one with every lobe, each opaque, cut by its alpha, and transparent.
inline constexpr std::array MATERIALS = {
    "assets/engine/stand_ins/plain.material",
    "assets/engine/stand_ins/plain_cut.material",
    "assets/engine/stand_ins/plain_clear.material",
    "assets/engine/stand_ins/whole.material",
    "assets/engine/stand_ins/whole_cut.material",
    "assets/engine/stand_ins/whole_clear.material",
};

} // namespace EngineStandIns

/**
 * @brief Read @p image from the engine's folder, at once and on the calling thread.
 *
 * @param image One of EngineImages.
 * @return The texture. It has no pixels, and the reason is logged, when the engine's folder does not serve it.
 */
inline TextureAsset readEngineImage(const EngineImage& image) {
    return readTexture(AssetFolder::engine(), std::string(image.name), image.use());
}

} // namespace Vkm::Engine
