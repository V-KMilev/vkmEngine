// The UI's fonts, as the hosts load them, and the one a text draws in.

#include <cstdio>
#include <filesystem>
#include <string>

#include "cook/font/font_bake.h"
#include "ecs/component/ui/ui_text.h"
#include "resource/asset/font_asset.h"
#include "resource/resource_manager.h"
#include "system/ui/ui_fonts.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

TEST("a host loads the engine's font and the project's, which a clear keeps, and a text naming no font draws in the engine's") {
    const fs::path root     = openCookingProject();
    const std::string title = "assets/fonts/title.ttf";
    addProjectFont(root, title);

    ResourceManager resources;
    loadFonts(resources, {title});
    const FontHandle engine  = uiFont(resources, "");
    const FontHandle project = uiFont(resources, title);
    REQUIRE(engine);
    REQUIRE(project);
    CHECK(engine != project);
    CHECK(resources.get(engine).isHidden());
    CHECK(resources.get(engine).name() == engineFont().generic_string());
    CHECK(!resources.get(project).isHidden());
    CHECK(resources.get(project).pixelHeight == Cook::FONT_BAKE_PIXELS);

    // As the editor does for another project.
    resources.clear();
    CHECK(uiFont(resources, "") == engine);
    CHECK(uiFont(resources, title) == project);

    loadFonts(resources, {});
    CHECK(!uiFont(resources, title));
    CHECK(uiFont(resources, "") == engine);
    CHECK(resources.countOfType<FontAsset>() == 1);
}

TEST("a font that does not load, or that the project does not list, is named once in the log and its text draws nothing") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/fonts/broken.ttf", "not a font at all");

    Screen screen;
    ResourceManager& resources = screen.frame.resources;
    loadFonts(resources, {"assets/fonts/broken.ttf", "assets/fonts/missing.ttf"});
    CHECK(uiFont(resources, ""));
    CHECK(countInLog("[Project] assets/fonts/broken.ttf: the font did not load") == 1);
    CHECK(countInLog("[Project] assets/fonts/missing.ttf: the font did not load") == 1);
    CHECK(countInLog("is not a font file") == 1);
    CHECK(countInLog("[Engine]") == 0);

    const EntityId canvas     = UI::canvas(screen.scene(), "HUD");
    const std::string fonts[] = {"assets/fonts/broken.ttf", "assets/fonts/missing.ttf", "assets/fonts/unlisted.ttf"};
    for (const std::string& font : fonts) {
        UIText text;
        text.text = "AV";
        text.font = font;
        screen.scene().add(screen.box(canvas, topLeft({0.0f, 0.0f}, {400.0f, 100.0f})), text);
    }
    for (int frame = 0; frame < 2; ++frame) CHECK(glyphsIn(screen.show()) == 0);
    for (const std::string& font : fonts) {
        std::printf("  %s\n", font.c_str());
        CHECK(countInLog("The font '" + font + "' is not loaded") == 1);
    }
}
