// The UI's fonts, as the hosts load them, and the one a text draws in.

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

TEST("a project font that does not load is reported, and its text draws nothing") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/fonts/broken.ttf", "not a font at all");

    ResourceManager resources;
    loadFonts(resources, {"assets/fonts/broken.ttf", "assets/fonts/missing.ttf"});
    CHECK(uiFont(resources, ""));
    CHECK(!uiFont(resources, "assets/fonts/broken.ttf"));
    CHECK(!uiFont(resources, "assets/fonts/missing.ttf"));
    CHECK(countInLog("[Project] assets/fonts/broken.ttf: the font did not load") == 1);
    CHECK(countInLog("[Project] assets/fonts/missing.ttf: the font did not load") == 1);
    CHECK(countInLog("is not a font file") == 1);
    CHECK(countInLog("[Engine]") == 0);
}

TEST("a text whose font is not loaded draws nothing, and the log names the font once") {
    Screen screen;
    const EntityId canvas = UI::canvas(screen.scene(), "HUD");
    for (int line = 0; line < 2; ++line) {
        const EntityId label = screen.box(canvas, topLeft({0.0f, 0.0f}, {400.0f, 100.0f}));
        UIText text;
        text.text = "AV";
        text.font = "assets/fonts/unlisted.ttf";
        screen.scene().add(label, text);
    }
    for (int frame = 0; frame < 2; ++frame) CHECK(glyphsIn(screen.show()) == 0);
    CHECK(countInLog("The font 'assets/fonts/unlisted.ttf' is not loaded") == 1);
}
