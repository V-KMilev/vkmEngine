// What a game shows first: the engine's ident and notice, then the project's logos, each timed from when it is first drawn.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_texture_pages.h"
#include "cook/cook.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "gl_backend.h"
#include "io/asset/asset_folder.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "system/splash/splash_system.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int QUARTER = 15;  ///< Ticks a frame that make a quarter second: the most a splash steps in one frame, so a frame stepped while the world is held steps it no further than another.

void addSplash(Screen& screen) {
    screen.game().engine().addSystem<SplashSystem>(SystemStage::Simulation);
}

void runSplash(Screen& screen, int frames, const std::function<void(int frame, float seconds)>& each) {
    bool owed = false, landed = false, held = false;
    int steps = 0;
    addSplash(screen);
    screen.game().run(frames, [&](int frame) {
        // No loading screen covers the world here, so frames are black from the splash's end until the renderer is ready. Their number depends on the machine, so their time does not count.
        if (!screen.game().engine().sceneChange().covered() && !screen.readiness().ready()) return;
        const bool pending = screen.readiness().splashPending;
        owed = owed || pending;
        if (landed && !held) ++steps;
        landed = landed || (owed && !pending);
        held   = pending;
        each(frame, landed ? 0.25f * static_cast<float>(steps) : -1.0f);
    }, QUARTER);
}

const Rect MIDDLE{WIDTH / 2 - 60, HEIGHT / 2 - 40, WIDTH / 2 + 60, HEIGHT / 2 + 40};  ///< Where a logo is drawn.

void projectLogo(const std::filesystem::path& root, const std::string& name) {
    const std::string logo(EngineImages::LOGO.name);
    std::filesystem::copy_file(AssetFolder::engine().resolve(logo), root / name);
    std::filesystem::copy_file(AssetFolder::engine().resolve(logo + ".import"), root / (name + ".import"));
    REQUIRE(Cook::cookAsset(AssetFolder::project(), AssetType::Texture, name, TextureUse{}));
}

// The splash, held at its start until the test lets it go on, as it waits for its images.
class HeldSplash : public SplashSystem {
    public:
        HeldSplash()  = default;
        ~HeldSplash() override = default;

        HeldSplash(const HeldSplash& other) = delete;
        HeldSplash& operator=(const HeldSplash& other) = delete;

        HeldSplash(HeldSplash && other) = delete;
        HeldSplash& operator=(HeldSplash && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            const bool pending = ctx.readiness.splashPending;
            ctx.readiness.splashPending = pending || m_held;
            SplashSystem::update(ctx);
            ctx.readiness.splashPending = pending;
        }

        void goOn() { m_held = false; }

    private:
        bool m_held = true;
};

std::set<GLuint> g_counted;    // The programs whose draws are counted.
int              g_draws = 0;  // Their draws since a test last took them.

void countDraw() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    g_draws += static_cast<int>(g_counted.count(static_cast<GLuint>(current)));
}

} // namespace

TEST("the engine's ident is drawn the same at each moment: its comet, its strike at six seconds, its caption after") {
    Screen screen;
    // No camera, so no world: the ident alone.
    const std::map<float, std::string> moments = {
        {0.5f, "ident_0.5"}, {3.0f, "ident_3"}, {5.75f, "ident_5.75"}, {6.0f, "ident_6"},
        {6.25f, "ident_6.25"}, {7.0f, "ident_7"}, {9.75f, "ident_9.75"},
    };
    std::map<float, Picture> taken;
    runSplash(screen, 4000, [&](int, float seconds) {
        if (moments.count(seconds)) taken[seconds] = screen.picture();
        if (seconds >= 10.0f) screen.game().engine().quit();
    });

    REQUIRE(taken.size() == moments.size());
    // Its caption, the notice along the bottom: dark until the strike, whole a second after it.
    const Rect caption{WIDTH / 2 - 80, HEIGHT - 16, WIDTH / 2 + 80, HEIGHT - 6};
    std::printf(
        "  caption at 5.75 s %.1f, at 7 s %.1f\n",
        luminance(taken[5.75f].mean(caption)),
        luminance(taken[7.0f].mean(caption))
    );
    CHECK(luminance(taken[5.75f].mean(caption)) < 1.0f);
    CHECK(luminance(taken[7.0f].mean(caption)) > 4.0f);
    CHECK(lit(taken[7.0f]) > 0.01f);
    for (const auto& [seconds, name] : moments) matchesReference(taken[seconds], name, screen.device());
}

TEST("the ident covers the world while it shows, and the world shows after it") {
    Screen screen;
    yard(screen.scene(), screen.resources());
    Picture during, after;
    bool drawable = false;
    runSplash(screen, 4000, [&](int, float seconds) {
        if (seconds == 7.0f) {
            during   = screen.picture();
            drawable = !screen.readiness().compiling();
        }
        if (seconds == 11.0f) {
            after = screen.picture();
            screen.game().engine().quit();
        }
    });

    REQUIRE(after.width == WIDTH);
    if (!drawable) std::printf("  the world's programs were still compiling under the ident\n");
    const Rect sky{0, 0, WIDTH, 12};
    CHECK(luminance(during.mean(MIDDLE)) > 5.0f);
    CHECK(luminance(during.mean(sky)) < 2.0f);
    CHECK(after.mean(sky).z > 60.0f);
}

TEST("a world that is ready under the splash is drawn there from its last entry's fade out on, and no sooner") {
    projectLogo(openCookingProject(), "logo.png");
    Screen screen;
    yard(screen.scene(), screen.resources());
    Project game;
    game.tickRate = 60;  // the screen's
    game.splash   = {{"logo.png", 1.0f}};
    screen.game().engine().open(game);
    HeldSplash& splash = screen.game().engine().addSystem<HeldSplash>(SystemStage::Simulation);

    constexpr int COMPILED = 100000;  // Frames the programs are given; the test's time limit ends one that runs on.
    const DrawHook hook{countDraw};
    bool ready = false;  // Whether the world is, while the splash is held, however long this machine compiles.
    std::vector<int> draws;  // The world's, in each frame of the splash from then on.
    const int gone = screen.game().runUntil(COMPILED, [&](int) {
        if (!screen.game().engine().sceneChange().covered()) return true;
        if (ready) {
            draws.push_back(std::exchange(g_draws, 0));
        } else if (screen.readiness().ready()) {
            ready     = true;
            g_counted = programsIn("scene/skybox");
            g_draws   = 0;
            splash.goOn();
        }
        return false;
    }, QUARTER);

    const auto drawn  = [](int count) { return count > 0; };
    const auto first  = std::find_if(draws.begin(), draws.end(), drawn);
    const float under = 0.25f * static_cast<float>(draws.size());
    const float last  = 0.25f * static_cast<float>(draws.end() - first);
    std::printf("  drawn in the last %.2f s of the %.2f s under the splash\n", last, under);
    REQUIRE(gone > 0);
    REQUIRE(under > IDENT_SECONDS);
    CHECK(last > 0.0f);
    CHECK(last <= SplashSystem::FADE_SECONDS);
    CHECK(std::all_of(first, draws.end(), drawn));
}

TEST("a splash's images are read off the frame: its first frame is black and owes them, then its logo shows") {
    Screen screen;
    bool firstOwed = false, firstBlack = false;
    int landedAt   = 0;
    Picture shown;
    runSplash(screen, 4000, [&](int frame, float seconds) {
        if (frame == 1) {
            firstOwed  = screen.readiness().splashPending;
            firstBlack = lit(screen.picture()) == 0.0f;
        }
        if (seconds == 0.0f) landedAt = frame;
        if (seconds == 7.0f) {
            shown = screen.picture();
            screen.game().engine().quit();
        }
    });

    std::printf("  the images landed on frame %d\n", landedAt);
    CHECK(firstOwed);
    CHECK(firstBlack);
    CHECK(landedAt > 1);
    CHECK(lit(shown) > 0.01f);
}

TEST("a splash's images are layers of the textures' pages while it shows, and let go of as it ends") {
    Screen screen;
    const GLTexturePages& pages = screen.gl().mirror().texturePages();
    const auto held = [&] {
        int images = 0;
        for (const EngineImage& image : {EngineImages::LOGO, EngineImages::IDENT_SHAPE, EngineImages::IDENT_GLOW, EngineImages::IDENT_CAPTION}) {
            if (pages.layersOf(GLTexturePages::kindOf(readEngineImage(image).params)) > 0) ++images;
        }
        return images;
    };
    int during = 0, after = -1;
    runSplash(screen, 4000, [&](int, float seconds) {
        if (seconds == 1.0f) during = held();
        if (seconds == 12.0f) {
            after = held();
            screen.game().engine().quit();
        }
    });

    CHECK(during == 4);
    CHECK(after == 0);
}

TEST("a project's splash whose cooked file does not read is said once, owes nothing and draws black") {
    const std::filesystem::path root = openCookingProject();
    projectLogo(root, "logo.png");
    const std::optional<TableRow> row = AssetFolder::project().find("logo.png", TextureUse{}.spelled());
    REQUIRE(row.has_value());
    writeText(AssetFolder::project().cookedFile(row->cooked), "not a texture");
    // As a game reads it: no cook to make it again.
    openAsRuntime();
    Screen screen;
    Project game;
    game.tickRate = 60;  // the screen's
    game.splash   = {{"logo.png", 2.0f}};
    screen.game().engine().open(game);

    bool owedAfter  = true;
    float litDuring = 1.0f;
    // The ident's ten seconds, then a second into the logo's span, which begins once its read has failed.
    runSplash(screen, 4000, [&](int, float seconds) {
        if (seconds == 11.0f) {
            owedAfter = screen.readiness().splashPending;
            litDuring = lit(screen.picture());
            screen.game().engine().quit();
        }
    });

    CHECK(!owedAfter);
    CHECK(litDuring == 0.0f);
    CHECK(countInLog("logo.png: could not be read") == 1);
}

TEST("a project's splash its table does not serve is said and left out, rather than shown as a black pause") {
    openCookingProject();
    Screen screen;
    // Up, so that the sky fills its frame.
    addEye(screen.scene(), {0.0f, 1.6f, 5.0f}, {0.0f, 6.0f, 0.0f});
    Project game;
    game.tickRate = 60;  // the screen's
    game.splash   = {{"uncooked.png", 2.0f}};
    screen.game().engine().open(game);

    bool owedAfter  = true;
    float litAfter  = 0.0f;
    // A second past the ident's ten, where the logo's span would be, the world's sky shows rather than a black pause.
    runSplash(screen, 4000, [&](int, float seconds) {
        if (seconds == 11.0f) {
            owedAfter = screen.readiness().splashPending;
            litAfter  = lit(screen.picture());
            screen.game().engine().quit();
        }
    });

    CHECK(!owedAfter);
    CHECK(litAfter > 0.9f);
    CHECK(countInLog("Splash image 'uncooked.png' is not in its asset table") == 1);
}

TEST("a project's plain splash shows its logo whole while it holds") {
    projectLogo(openCookingProject(), "logo.png");
    Screen screen;
    Project game;
    game.tickRate = 60;  // the screen's
    game.splash   = {{"logo.png", 2.0f}};
    screen.game().engine().open(game);
    Picture held;
    // A second's fade in after the ident's ten, then the middle of its hold.
    runSplash(screen, 4000, [&](int, float seconds) {
        if (seconds == 12.0f) {
            held = screen.picture();
            screen.game().engine().quit();
        }
    });

    REQUIRE(held.width == WIDTH);
    CHECK(lit(held) > 0.01f);
    matchesReference(held, "splash", screen.device());
}
