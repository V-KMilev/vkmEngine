// What a frame is drawn with: the project's settings, the game's changes, and over them the player's tier and options.

#include <algorithm>
#include <cmath>
#include <iterator>

#include "vkm_log/assert.h"

#include "core/graphics.h"
#include "io/project/render_settings.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr GraphicsPreset TIERS[] = {
    GraphicsPreset::Performance, GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Max
};

constexpr bool RenderSettings::*EFFECTS[] = {
    &RenderSettings::gtao, &RenderSettings::ssr, &RenderSettings::bloom, &RenderSettings::softShadows
};

RenderSettings everyEffect() {
    RenderSettings look;
    look.gtao = look.ssr = look.bloom = look.softShadows = true;
    return look;
}

} // namespace

TEST("an effect the project has off stays off at every tier and choice, and a higher tier brings back what a lower one took") {
    for (const auto off : EFFECTS) {
        RenderSettings look = everyEffect();
        look.*off = false;
        Graphics graphics;
        graphics.setProject(look);
        const auto allButOff = [&](const GraphicsChoices& chosen) {
            const RenderSettings drawn = graphics.drawnWith(chosen);
            return std::all_of(std::begin(EFFECTS), std::end(EFFECTS), [&](auto effect) { return drawn.*effect == (effect != off); });
        };

        // Asked for by a tier, by the player's own choice of each, and by the game.
        GraphicsChoices chosen;
        chosen.setQuality(GraphicsPreset::Max);
        CHECK(allButOff(chosen));
        chosen.gtao = chosen.ssr = chosen.bloom = chosen.softShadows = true;
        CHECK(allButOff(chosen));
        graphics.set(everyEffect());
        CHECK(allButOff({}));

        chosen.setQuality(GraphicsPreset::Performance);
        CHECK(!graphics.drawnWith(chosen).bloom);
        CHECK(!graphics.drawnWith(chosen).softShadows);
        chosen.setQuality(GraphicsPreset::Max);
        CHECK(allButOff(chosen));
    }
}

TEST("each tier sets every field a tier owns, and quality() names the tier the frame is drawn at") {
    for (const bool allEffects : {true, false}) {
        RenderSettings look = everyEffect();
        if (!allEffects) look.ssr = look.softShadows = false;
        Graphics graphics;
        graphics.setProject(look);
        const auto drawnAt = [&](GraphicsPreset tier) {
            GraphicsChoices chosen;
            chosen.setQuality(tier);
            return graphics.drawnWith(chosen);
        };

        GraphicsChoices chosen;
        for (const GraphicsPreset tier : TIERS) {
            chosen.setQuality(tier);
            CHECK(graphics.quality(chosen) == tier);
        }

        // Performance and Max differ in every field a tier sets, so a field a tier forgot shows.
        const RenderSettings max = drawnAt(GraphicsPreset::Max);
        const RenderSettings low = drawnAt(GraphicsPreset::Performance);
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

        // An option chosen beside the tier is no tier, but for one that no tier sets.
        chosen.setQuality(GraphicsPreset::Max);
        chosen.occlusionCulling = true;
        CHECK(graphics.quality(chosen) == GraphicsPreset::Max);
        chosen.renderScale = 0.8f;
        CHECK(!graphics.quality(chosen).has_value());
        // The tier chosen again drops the option, and keeps the culling.
        chosen.setQuality(GraphicsPreset::Max);
        CHECK(!chosen.renderScale.has_value());
        CHECK(chosen.occlusionCulling == true);
    }
}

TEST("what the player chose is drawn over what the game changes, which is dropped with the game and never the player's") {
    Graphics graphics;
    graphics.setProject(everyEffect());
    GraphicsChoices chosen;
    chosen.bloom = false;

    RenderSettings dream = graphics.settings();
    dream.exposure    = 2.5f;
    dream.renderScale = 0.75f;
    graphics.set(dream);
    CHECK(graphics.drawnWith(chosen).exposure == 2.5f);
    CHECK(graphics.drawnWith(chosen).renderScale == 0.75f);
    CHECK(!graphics.drawnWith(chosen).bloom);
    chosen.renderScale = 0.5f;
    CHECK(graphics.drawnWith(chosen).renderScale == 0.5f);

    graphics.reset();
    CHECK(graphics.drawnWith({}) == graphics.project());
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
