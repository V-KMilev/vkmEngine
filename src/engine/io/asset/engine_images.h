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
 * @brief The engine's own images, which the build of the engine cooks (`vkm_cook --engine`). Read them with readEngineImage().
 */
namespace EngineImages {

inline constexpr EngineImage BRDF_TABLE      {"assets/lut/brdf_dfg.png", TextureUsage::Data, EngineReader::Game};                     ///< The table of the split-sum approximation, by the cosine of the view angle (x) and the roughness (y): the scale and the bias for the prefiltered light, and the albedo of the sheen.
inline constexpr EngineImage MISSING         {"assets/textures/missing.png", TextureUsage::Color, EngineReader::Game};                ///< The checker that is drawn where a texture is missing.
inline constexpr EngineImage IDENT_LOGO      {"assets/logo/vkm_engine_logo_mono.png", TextureUsage::Color, EngineReader::Game};       ///< The engine's logo on the splash.
inline constexpr EngineImage IDENT_SHAPE     {"assets/logo/vkm_engine_logo_mono_shape.png", TextureUsage::Data, EngineReader::Game};  ///< How far each texel is from the edge of IDENT_LOGO, in heights of the logo: gray inside it, alpha outside.
inline constexpr EngineImage IDENT_GLOW      {"assets/logo/vkm_engine_logo_mono_glow.png", TextureUsage::Data, EngineReader::Game};   ///< The coverage of IDENT_LOGO, blurred past its edges: gray with a narrow blur, alpha with a wide one.
inline constexpr EngineImage IDENT_CAPTION   {"assets/logo/vkm_engine_notice.png", TextureUsage::Color, EngineReader::Game};          ///< The line of text under IDENT_LOGO.
inline constexpr EngineImage STUDIO          {"assets/editor/studio.hdr", TextureUsage::Data, EngineReader::Editor};                    ///< The room that lights the editor's previews, as an equirectangular image.
inline constexpr EngineImage EDITOR_MARK     {"assets/logo/vkm_engine_mark.png", TextureUsage::Data, EngineReader::Editor};
inline constexpr EngineImage EDITOR_LOGO     {"assets/logo/vkm_engine_logo_mono.png", TextureUsage::Data, EngineReader::Editor};        ///< Shown while a world loads.
inline constexpr EngineImage NEUTRAL_GRADING {"assets/grading/neutral.png", TextureUsage::Data, EngineReader::Editor};                  ///< The grading strip that changes nothing. Render Settings copies it into a project.

/// Every image above, for the build of the engine to cook.
inline constexpr std::array ALL = {
    BRDF_TABLE, MISSING, IDENT_LOGO, IDENT_SHAPE, IDENT_GLOW, IDENT_CAPTION, STUDIO, EDITOR_MARK, EDITOR_LOGO, NEUTRAL_GRADING,
};

} // namespace EngineImages

inline constexpr const char* ENGINE_UI_FONT         = "assets/fonts/Roboto-Medium.ttf";   ///< A UIText that names no font is drawn in it.
inline constexpr const char* ENGINE_UI_FONT_LICENSE = "assets/fonts/Roboto-LICENSE.txt";  ///< Goes into every package with the font.
inline constexpr const char* ENGINE_ICON            = "assets/logo/vkm_engine_icon.png";  ///< A window's icon when the project names none (Project::icon). Read as a PNG, not cooked.

/// The assets that the renderer draws as stand-ins (docs/render/arrival.md, "The stand-ins").
namespace EngineStandIns {

inline constexpr const char* MODEL  = "assets/meshes/stand_in.glb";
inline constexpr int         MESHES = 2;  ///< In MODEL: the cube, then the same cube skinned to one bone.

/// A plain material and one with every lobe, each opaque, cut by its alpha, and transparent.
inline constexpr std::array MATERIALS = {
    "assets/materials/stand_in_plain.material",
    "assets/materials/stand_in_plain_cut.material",
    "assets/materials/stand_in_plain_clear.material",
    "assets/materials/stand_in_whole.material",
    "assets/materials/stand_in_whole_cut.material",
    "assets/materials/stand_in_whole_clear.material",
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
