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

constexpr float SECOND_AT_GEIST_SIZE = 0.9014f;  ///< Makes the second font look as large as Geist. ImGui sizes a font by its height from ascent to descent: 1300 / 1000 of the em in Geist, 2400 / 2048 in Roboto, and 2350 / 2000 in JuliaMono, which is 0.3 % more.

constexpr float SIGN_DROP = 0.2f;  ///< How far an icon goes down to stand on the line of the text, of the text's size.

// A sign that an agent or a test run writes, and the icon that is drawn for it in a face that lacks it.
constexpr ImWchar SIGNS[][2] = {
    {0x2713, 0xe06c}, {0x2714, 0xe06c}, {0x2705, 0xe06c},  // check
    {0x2717, 0xe1b2}, {0x2718, 0xe1b2}, {0x274c, 0xe1b2},  // x
    {0x26a0, 0xe193},                                      // alert-triangle
    {0x2b50, 0xe176},                                      // star
    {0xfe0f, 0x200b},                                      // asks for a sign in color, and draws nothing itself
};

ImFont* addFace(const char* file, const char* behindIt) {
    ImGuiIO& io = ImGui::GetIO();
    const std::string geist  = editorFontFile(file).string();
    const std::string second = editorFontFile(behindIt).string();
    ImFontConfig ink;
    ink.RasterizerMultiply = EditorStyle::TEXT_INK;
    ImFont* face = io.Fonts->AddFontFromFileTTF(geist.c_str(), EditorStyle::REFERENCE_FONT_SIZE, &ink);
    if (!face) {
        LOG_WARNING("Editor font %s failed to load", geist.c_str());
        return nullptr;
    }
    ImFontConfig behind;
    behind.MergeMode          = true;
    behind.ExtraSizeScale     = SECOND_AT_GEIST_SIZE;
    behind.RasterizerMultiply = ink.RasterizerMultiply;
    if (!io.Fonts->AddFontFromFileTTF(second.c_str(), EditorStyle::REFERENCE_FONT_SIZE, &behind)) {
        LOG_WARNING("Editor font %s failed to load; text Geist does not hold draws as boxes", second.c_str());
    }
    ImFontConfig signs;
    signs.MergeMode   = true;
    signs.GlyphOffset = ImVec2(0.0f, SIGN_DROP * EditorStyle::REFERENCE_FONT_SIZE);
    io.Fonts->AddFontFromFileTTF(editorFontFile(ICON_FONT).string().c_str(), EditorStyle::REFERENCE_FONT_SIZE, &signs);
    for (const auto& [written, drawn] : SIGNS) {
        if (!face->IsGlyphInFont(written)) face->AddRemapChar(written, drawn);
    }
    return face;
}

} // namespace

std::filesystem::path editorFontFile(std::string_view name) {
    return AssetFolder::engine().assetsDir() / Roots::FONTS_FOLDER / name;
}

void loadEditorFonts() {
    if (!addFace("Geist-Regular.ttf", "Roboto-Regular.ttf")) LOG_WARNING("The editor's text takes the ImGui default font");
    ImFont* heading = addFace("Geist-Medium.ttf", "Roboto-Medium.ttf");
    if (!heading) LOG_WARNING("The editor's headings take the text font");
    EditorStyle::setHeadingFont(heading);
    ImFont* code = addFace("GeistMono-Regular.ttf", "JuliaMono-Regular.ttf");
    if (!code) LOG_WARNING("A compiler's output takes the text font");
    EditorStyle::setCodeFont(code);
}

} // namespace Vkm::Engine
