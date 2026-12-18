// Quality tiers and a player's graphics choices: what a settings screen changes, and what it can never change.

#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"

#include "core/graphics.h"
#include "io/json/own_file.h"

#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

constexpr GraphicsPreset TIERS[] = {
    GraphicsPreset::Performance, GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Max
};

RenderSettings everyEffect() {
    RenderSettings look;
    look.gtao = look.ssr = look.bloom = look.softShadows = true;
    return look;
}

bool sameChoices(const RenderSettings& a, const RenderSettings& b) {
    return a.msaaSamples == b.msaaSamples && a.shadowResolution == b.shadowResolution
        && a.probeResolution == b.probeResolution && a.textureAnisotropy == b.textureAnisotropy
        && a.renderScale == b.renderScale
        && a.ssrHalfResolution == b.ssrHalfResolution && a.gtao == b.gtao && a.ssr == b.ssr
        && a.bloom == b.bloom && a.softShadows == b.softShadows && a.occlusionCulling == b.occlusionCulling;
}

} // namespace

TEST("a quality tier never turns on an effect the project has off, and a higher one brings back what a lower one took") {
    RenderSettings look = everyEffect();
    look.ssr  = false;
    look.gtao = false;
    Graphics graphics;
    graphics.setProject(look);

    graphics.setQuality(GraphicsPreset::Max);
    CHECK(!graphics.settings().ssr);
    CHECK(!graphics.settings().gtao);
    CHECK(graphics.settings().bloom);
    CHECK(graphics.settings().softShadows);

    // Nor does a setting a game writes by hand.
    RenderSettings asked = graphics.settings();
    asked.ssr = true;
    graphics.set(asked);
    CHECK(!graphics.settings().ssr);

    graphics.setQuality(GraphicsPreset::Performance);
    CHECK(!graphics.settings().bloom);
    CHECK(!graphics.settings().softShadows);
    graphics.setQuality(GraphicsPreset::Max);
    CHECK(graphics.settings().bloom);
    CHECK(graphics.settings().softShadows);
}

TEST("each tier sets every field a tier owns, and quality() names the tier the frame is drawn at") {
    for (const bool allEffects : {true, false}) {
        RenderSettings look = everyEffect();
        if (!allEffects) look.ssr = look.softShadows = false;
        Graphics graphics;
        graphics.setProject(look);

        for (const GraphicsPreset tier : TIERS) {
            graphics.setQuality(tier);
            CHECK(graphics.quality() == std::optional<GraphicsPreset>(tier));
        }

        // Performance and Max differ in every field a tier sets, so a field a tier forgot shows.
        graphics.setQuality(GraphicsPreset::Max);
        const RenderSettings max = graphics.settings();
        graphics.setQuality(GraphicsPreset::Performance);
        const RenderSettings low = graphics.settings();
        CHECK(low.msaaSamples < max.msaaSamples);
        CHECK(low.shadowResolution < max.shadowResolution);
        CHECK(low.probeResolution < max.probeResolution);
        CHECK(low.textureAnisotropy < max.textureAnisotropy);
        CHECK(low.renderScale < max.renderScale);
        CHECK(low.ssrHalfResolution != max.ssrHalfResolution);
        CHECK((!low.gtao && !low.ssr && !low.bloom && !low.softShadows));
        CHECK((max.gtao && max.bloom));
        CHECK(max.ssr == allEffects);
        CHECK(max.softShadows == allEffects);
        graphics.setQuality(GraphicsPreset::Max);
        CHECK(sameChoices(graphics.settings(), max));

        // A field a tier sets, changed by hand, is no tier; one it does not set leaves the tier.
        RenderSettings scaled = graphics.settings();
        scaled.exposure         = 2.5f;
        scaled.occlusionCulling = !scaled.occlusionCulling;
        graphics.set(scaled);
        CHECK(graphics.quality() == std::optional<GraphicsPreset>(GraphicsPreset::Max));
        scaled.renderScale = 0.8f;
        graphics.set(scaled);
        CHECK(!graphics.quality().has_value());
    }
}

TEST("a player's graphics and window choices are kept in their file, a window choice once it is made, and drawn with at the next start") {
    const std::filesystem::path file = scratch() / "player" / "graphics.json";
    RenderSettings look = everyEffect();
    look.exposure = 0.5f;
    {
        Graphics graphics;
        graphics.setProject(look);
        graphics.persistChoicesIn(file);
        graphics.setQuality(GraphicsPreset::Low);
        RenderSettings culled = graphics.settings();
        culled.occlusionCulling = true;
        graphics.set(culled);
        // Not written while not made, so the host's stays.
        for (const char* key : {"window", "vsync", "frameCap"}) CHECK(!readOwnFile(file).contains(key));
        graphics.setWindowMode(WindowMode::Fullscreen);
        graphics.setVSync(false);
        graphics.setFrameCap(144);
    }

    Graphics next;
    next.setProject(look);
    CHECK(next.quality() != std::optional<GraphicsPreset>(GraphicsPreset::Low));
    next.persistChoicesIn(file);
    CHECK(next.quality() == std::optional<GraphicsPreset>(GraphicsPreset::Low));
    CHECK(next.settings().occlusionCulling);
    CHECK(next.window().mode == std::optional<WindowMode>(WindowMode::Fullscreen));
    CHECK(next.window().vsync == std::optional<bool>(false));
    CHECK(next.window().frameCap == std::optional<int>(144));
    // The project's look is not a choice: it is never kept for the player.
    CHECK(next.settings().exposure == 0.5f);
    CHECK(countInLog("graphics.json") == 0);
}

TEST("a damaged graphics file costs the player their choices, never the project's look") {
    const std::filesystem::path file = scratch() / "graphics.json";
    const RenderSettings look = everyEffect();

    // A sample count the renderer does not take keeps the project's, as a value of the wrong type does; the rest are taken.
    writeText(file, R"({"msaaSamples": 3, "bloom": false, "renderScale": 0.75})");
    Graphics refused;
    refused.setProject(look);
    refused.persistChoicesIn(file);
    CHECK(refused.settings().msaaSamples == look.msaaSamples);
    CHECK(!refused.settings().bloom);
    CHECK(refused.settings().renderScale == 0.75f);
    CHECK(countInLog("holds msaaSamples the renderer does not take") == 1);
    // A window choice it does not hold is the host's.
    CHECK(!refused.window().mode.has_value());

    // A choice of the wrong type keeps the project's or the host's alone; the rest are taken.
    writeText(file, R"({"bloom": "off", "renderScale": 0.75, "window": "Sideways", "vsync": "off", "frameCap": 60})");
    Graphics kept;
    kept.setProject(look);
    kept.persistChoicesIn(file);
    CHECK(kept.settings().bloom);
    CHECK(kept.settings().renderScale == 0.75f);
    CHECK(!kept.window().mode.has_value());
    CHECK(!kept.window().vsync.has_value());
    CHECK(kept.window().frameCap == std::optional<int>(60));
    CHECK(countInLog("holds bloom") == 1);
    CHECK(countInLog("holds window") == 1);
    CHECK(countInLog("holds vsync") == 1);

    // Not JSON at all: a fresh start, said once.
    writeText(file, "{ not json");
    Graphics fresh;
    fresh.setProject(look);
    fresh.persistChoicesIn(file);
    CHECK(sameChoices(fresh.settings(), look));
    CHECK(countInLog("starting afresh") == 1);
}

TEST("what the renderer takes is checked once, where the project's settings and a game's come in") {
    RenderSettings odd;
    odd.msaaSamples       = 3;
    odd.shadowResolution  = 3000;
    odd.probeResolution   = 300;
    odd.renderScale       = std::nextafter(RenderSettings::MIN_RENDER_SCALE, 0.0f);
    odd.textureAnisotropy = 0;
    odd.exposureMinimum   = -RenderSettings::MOST_EXPOSURE_STOPS - 0.5f;
    odd.exposureMaximum   = RenderSettings::MOST_EXPOSURE_STOPS;
    Graphics graphics;
    graphics.setProject(odd);
    const RenderSettings defaults;
    CHECK(graphics.settings().msaaSamples == defaults.msaaSamples);
    CHECK(graphics.settings().shadowResolution == defaults.shadowResolution);
    CHECK(graphics.settings().probeResolution == defaults.probeResolution);
    CHECK(graphics.settings().renderScale == defaults.renderScale);
    CHECK(graphics.settings().textureAnisotropy == defaults.textureAnisotropy);
    CHECK(graphics.settings().exposureMinimum == defaults.exposureMinimum);
    CHECK(graphics.settings().exposureMaximum == RenderSettings::MOST_EXPOSURE_STOPS);
    CHECK(countInLog("not a value the renderer takes") == 6);

    // A range's ends are in it, and what is just past one is not.
    const auto scaled = [&](float scale) {
        RenderSettings look;
        look.renderScale = scale;
        graphics.setProject(look);
        return graphics.settings().renderScale;
    };
    CHECK(scaled(RenderSettings::MIN_RENDER_SCALE) == RenderSettings::MIN_RENDER_SCALE);
    CHECK(scaled(RenderSettings::MAX_RENDER_SCALE) == RenderSettings::MAX_RENDER_SCALE);
    CHECK(scaled(std::nextafter(RenderSettings::MAX_RENDER_SCALE, 2.0f)) == defaults.renderScale);

    // A game's mistake asserts; where asserts are off, it is said and keeps what was drawn with.
    if (!Vkm::Log::ASSERTS) {
        RenderSettings game = graphics.settings();
        game.msaaSamples = 6;
        game.bloom       = false;
        graphics.set(game);
        CHECK(graphics.settings().msaaSamples == defaults.msaaSamples);
        CHECK(!graphics.settings().bloom);
    }
}
