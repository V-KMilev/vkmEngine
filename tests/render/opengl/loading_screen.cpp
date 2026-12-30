// The loading screen as it draws: the engine's own in a game and in an editor's view, and a game's picture under its steps, each compared with what this GPU drew when it was made (matchesReference, gpu.h), and the one picture it holds.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "asset/gl_asset_mirror.h"
#include "asset/gl_texture_pages.h"
#include "cook/cook.h"
#include "gl_backend.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/project/project.h"
#include "resource/asset/texture_asset.h"
#include "system/ui/ui_fonts.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int COVERED = 6;  ///< Frames into an arrival the screen is taken at: its content in, the sheen part way across the bar at work.

constexpr uint32_t TEXTURES = 2000;  ///< Sent up a smallest piece each few frames, so the screen stands at its assets' step, the same on any machine.
constexpr uint32_t SIDE     = 64;

// Each covered frame's work is spent first, so the screen stands where it does on any machine.
Picture covered(Arriving& arrival, const Project& game) {
    Screen& screen     = arrival.screen;
    ResourceManager& r = screen.resources();
    screen.game().engine().open(game);
    loadFonts(r, {});
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    Picture taken;
    arrival.play([&] { yard(screen.scene(), r); }, [&] {
        yard(screen.scene(), r);
        for (uint32_t i = 0; i < TEXTURES; ++i) {
            texture(r, "test:map" + std::to_string(i), SIDE, TextureUsage::Color, white);
        }
    }, [&](int after) {
        if (after < COVERED) return false;
        taken = screen.picture();
        return true;
    });
    return taken;
}

// The engine draws nothing around a view, so the view's picture stands in black where the view is.
Picture inWindow(const Picture& view, uint32_t left, uint32_t top) {
    Picture whole;
    whole.width  = WIDTH;
    whole.height = HEIGHT;
    whole.rgb.assign(static_cast<size_t>(WIDTH) * HEIGHT * 3, 0);
    for (uint32_t y = 0; y < view.height; ++y) {
        const uint8_t* row = view.rgb.data() + static_cast<size_t>(y) * view.width * 3;
        uint8_t* into = whole.rgb.data() + (static_cast<size_t>(top + y) * WIDTH + left) * 3;
        std::copy(row, row + static_cast<size_t>(view.width) * 3, into);
    }
    return whole;
}

Project named(const std::string& name) {
    Project game;
    game.name     = name;
    game.tickRate = 60;  // the screen's
    return game;
}

} // namespace

TEST("the loading screen draws as it did: the engine's own, in a game and in an editor's view, and a game's picture") {
    // Four by three, so a wide screen crops its top and its foot; bands of color, so a crop or a stretch shows.
    const std::filesystem::path root = openCookingProject();
    constexpr int WIDE = 160, TALL = 120;
    std::vector<uint8_t> texels(static_cast<size_t>(WIDE) * TALL * 4, 255);
    for (int y = 0; y < TALL; ++y) {
        for (int x = 0; x < WIDE; ++x) {
            uint8_t* texel = &texels[(static_cast<size_t>(y) * WIDE + x) * 4];
            texel[0] = static_cast<uint8_t>(255 * x / WIDE);
            texel[1] = static_cast<uint8_t>(y / (TALL / 6) % 2 == 0 ? 200 : 60);
            texel[2] = static_cast<uint8_t>(255 * y / TALL);
        }
    }
    writeImage(root / "loading/square.png", WIDE, TALL, 4, texels);
    REQUIRE(Cook::cookAsset(AssetFolder::project(), AssetType::Texture, "loading/square.png", TextureUse{}));

    struct Row {
        const char* reference;
        const char* picture;
        bool        inView;
    };
    constexpr Row ROWS[] = {
        {"loading_game", "", false},
        {"loading_view", "", true},
        {"loading_picture", "loading/square.png", false}
    };
    for (const auto& [reference, picture, inView] : ROWS) {
        std::printf("  %s\n", reference);
        Arriving arrival;
        if (inView) arrival.screen.chrome().viewport = {WIDTH / 8, HEIGHT / 8, WIDTH * 3 / 4, HEIGHT * 3 / 4};
        Project game = named("Yard");
        game.loading.picture = picture;
        const Picture shown = covered(arrival, game);
        REQUIRE(shown.width == (inView ? WIDTH * 3 / 4 : WIDTH));
        REQUIRE(shown.height == (inView ? HEIGHT * 3 / 4 : HEIGHT));
        matchesReference(inView ? inWindow(shown, WIDTH / 8, HEIGHT / 8) : shown, reference, arrival.screen.device());
    }
}

TEST("a cover that shows another picture than the last begins as the shade, fades that picture in once it is up, and keeps no other") {
    const std::filesystem::path root = openCookingProject();
    constexpr int WIDE = 160, TALL = 120;
    const auto paint = [&](const std::string& name, int wide, int tall, const glm::u8vec4& color) {
        std::vector<uint8_t> texels;
        for (int i = 0; i < wide * tall; ++i) texels.insert(texels.end(), {color.x, color.y, color.z, color.w});
        writeImage(root / name, wide, tall, 4, texels);
        REQUIRE(Cook::cookAsset(AssetFolder::project(), AssetType::Texture, name, TextureUse{}));
        return GLTexturePages::kindOf(readTexture(AssetFolder::project(), name, {}).params);
    };
    const GLTexturePages::Kind red   = paint("loading/red.png", WIDE, TALL, {230, 10, 10, 255});
    const GLTexturePages::Kind green = paint("loading/green.png", TALL, WIDE, {10, 230, 10, 255});

    Arriving arrival;
    Screen& screen = arrival.screen;
    Project game   = named("Yard");
    game.loading.picture = "loading/red.png";
    screen.game().engine().open(game);
    const GLTexturePages& pages = screen.gl().mirror().texturePages();

    // The world waits for a texture until the picture has shown.
    TextureHandle decoding;
    std::vector<glm::vec3> middles;
    uint32_t reds = 0;
    const Rect middle = Rect::around({WIDTH / 2, HEIGHT / 2}, 8);
    constexpr float  DARK    = 40.0f;   // of 255, over the shade
    constexpr float  WHOLE   = 220.0f;  // under the green picture's own
    constexpr size_t LONGEST = 2000;    // It only stops a hang.
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        reds                 = pages.layersOf(red);
        game.loading.picture = "loading/green.png";
        screen.game().engine().open(game);
        yard(screen.scene(), screen.resources());
        TextureAsset texture;
        texture.loading = true;
        decoding        = screen.resources().add(std::move(texture), "test:decoding");
    }, [&](int) {
        middles.push_back(screen.picture().mean(middle));
        if (middles.back().y < WHOLE && middles.size() < LONGEST) return false;
        screen.resources().edit(decoding).loading = false;
        return true;
    });

    std::printf("  %zu frames from the ask to the picture whole\n", middles.size());
    CHECK(reds == 1u);
    CHECK(middles.front().y < DARK);
    CHECK(middles.back().y >= WHOLE);
    for (const glm::vec3& seen : middles) CHECK(seen.x < DARK);
    CHECK(pages.layersOf(green) == 1u);
    CHECK(pages.layersOf(red) == 0u);
}
