// The parts of the editor's look that are behavior.

#include <algorithm>
#include <cfloat>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "debug/draw/debug_palette.h"
#include "ui/style/editor_fonts.h"
#include "ui/style/editor_style.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("the editor's text is Geist, and still draws the Cyrillic and the Greek it drew in Roboto, and what programs write is in letters and signs of one width") {
    Pointer pointer;
    loadEditorFonts();

    const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    REQUIRE(atlas->Fonts.Size == 3);
    ImFont* text    = atlas->Fonts[0];
    ImFont* heading = atlas->Fonts[1];
    ImFont* code    = atlas->Fonts[2];
    CHECK(EditorStyle::headingFont() == heading);
    CHECK(EditorStyle::codeFont() == code);
    // A Latin letter, one with a stroke, the Cyrillic Zhe and small Ya, and the Greek Omega, which Geist does not have.
    const ImWchar letters[] = {0x0041, 0x0142, 0x0416, 0x044F, 0x03A9};
    for (ImFont* face : {text, heading, code}) {
        // The third holds the icons that stand for the signs an agent writes.
        REQUIRE(face->Sources.Size == 3);
        CHECK(std::string(face->Sources[0]->Name).rfind("Geist", 0) == 0);
        CHECK(std::string(face->Sources[1]->Name).rfind(face == code ? "JuliaMono-" : "Roboto-", 0) == 0);
        for (const ImWchar letter : letters) CHECK(face->IsGlyphInFont(letter));
    }
    const auto width = [&](const char* line) { return code->CalcTextSizeA(EditorStyle::REFERENCE_FONT_SIZE, FLT_MAX, 0.0f, line).x; };
    CHECK(width("iiii il;.") == width("    ^~~WM"));
    // What an agent draws in its terminal: frames, blocks, dots of Braille, stars that turn, arrows and marks.
    const ImWchar signs[] = {0x2500, 0x256D, 0x2588, 0x259B, 0x2839, 0x28FF, 0x2722, 0x2733, 0x2736, 0x273B, 0x273D, 0x23BF, 0x23F5, 0x25D0, 0x25EF, 0x276F, 0x2315, 0x2714};
    ImFontBaked* baked = code->GetFontBaked(EditorStyle::REFERENCE_FONT_SIZE);
    for (const ImWchar sign : signs) {
        CHECK(baked->FindGlyphNoFallback(sign) != nullptr);
        CHECK(baked->GetCharAdvance(sign) < baked->GetCharAdvance('0') * 1.01f);
    }
    EditorStyle::setHeadingFont(nullptr);
    EditorStyle::setCodeFont(nullptr);
}

TEST("no design size, color or share of a color is written as a number in px, IM_COL32, ImVec4 or faded at a call site of the editor's: each is a name of EditorStyle's or of its file") {
    const std::filesystem::path editor = VKM_TEST_EDITOR_DIR;
    const std::string style = (editor / "ui" / "style").generic_string() + "/";
    REQUIRE(std::filesystem::is_directory(editor));

    // A design size as a number, alone or as one of a choice; a color whose parts start with a number; a share between 0 and 1 as a number in a color or in faded; or ImGui's own name for white or black.
    const std::regex written(
        R"(\bpx\(\s*([^()]*[?:]\s*)?-?[0-9.]+f?\s*[:)])"
        R"(|IM_COL32\(\s*[0-9])"
        R"(|ImVec4(\s+\w+)?\s*[({]\s*-?[0-9.])"
        R"(|(ImVec4(\s+\w+)?\s*[({]|\bfaded\()[^(){}]*[,?:]\s*0?\.[0-9]*[1-9][0-9]*f?\s*[,:)}])"
        R"(|IM_COL32_(WHITE|BLACK))"
    );
    // A constant's declaration, with its name in capitals, gives one a name.
    const std::regex named(R"(^\s*(inline\s+|static\s+)*constexpr\s+[\w:]+\s+[A-Z][A-Z0-9_]*\s*[=({])");

    std::vector<std::string> found;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(editor)) {
        const std::filesystem::path& path = entry.path();
        const std::string extension = path.extension().string();
        if (!entry.is_regular_file() || (extension != ".h" && extension != ".cpp")) continue;
        if (path.generic_string().rfind(style, 0) == 0) continue;
        std::ifstream file(path);
        std::string   line;
        for (int number = 1; std::getline(file, line); ++number) {
            const std::string code = line.substr(0, line.find("//"));
            if (!std::regex_search(code, written) || std::regex_search(code, named)) continue;
            found.push_back(
                std::filesystem::relative(path, editor).generic_string() + ":" + std::to_string(number)
            );
        }
    }
    std::sort(found.begin(), found.end());
    CHECK(found == std::vector<std::string>{});
}
