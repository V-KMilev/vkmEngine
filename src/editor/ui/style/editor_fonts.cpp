#define VKM_LOG_CATEGORY "EDITOR"

#include "ui/style/editor_fonts.h"

#include <string>

#include <imgui.h>

#include "vkm_log/logger.h"

#include "io/asset/asset_folder.h"
#include "io/project/roots.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

constexpr float ROBOTO_AT_GEIST_SIZE = 0.9014f;  ///< Makes Roboto look as large as Geist. ImGui sizes a font by its height from ascent to descent, 2400 / 2048 of the em in Roboto and 1300 / 1000 in Geist.

ImFont* addFace(const char* weight) {
    ImGuiIO& io = ImGui::GetIO();
    const std::string geist  = editorFontFile(std::string("Geist-") + weight + ".ttf").string();
    const std::string roboto = editorFontFile(std::string("Roboto-") + weight + ".ttf").string();
    ImFontConfig ink;
    ink.RasterizerMultiply = EditorStyle::TEXT_INK;
    ImFont* face = io.Fonts->AddFontFromFileTTF(geist.c_str(), EditorStyle::REFERENCE_FONT_SIZE, &ink);
    if (!face) {
        LOG_WARNING("Editor font %s failed to load", geist.c_str());
        return nullptr;
    }
    ImFontConfig behind;
    behind.MergeMode          = true;
    behind.ExtraSizeScale     = ROBOTO_AT_GEIST_SIZE;
    behind.RasterizerMultiply = ink.RasterizerMultiply;
    if (!io.Fonts->AddFontFromFileTTF(roboto.c_str(), EditorStyle::REFERENCE_FONT_SIZE, &behind)) {
        LOG_WARNING("Editor font %s failed to load; text Geist does not hold draws as boxes", roboto.c_str());
    }
    return face;
}

} // namespace

std::filesystem::path editorFontFile(std::string_view name) {
    return AssetFolder::engine().assetsDir() / Roots::FONTS_FOLDER / name;
}

void loadEditorFonts() {
    if (!addFace("Regular")) LOG_WARNING("The editor's text takes the ImGui default font");
    ImFont* heading = addFace("Medium");
    if (!heading) LOG_WARNING("The editor's headings take the text font");
    EditorStyle::setHeadingFont(heading);
}

} // namespace Vkm::Engine
