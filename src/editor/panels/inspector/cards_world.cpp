#include "panels/inspector/cards.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

#include <imgui.h>

#include "actions/component_actions.h"
#include "ecs/component/landscape/water.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/scene.h"
#include "core/frame/visibility.h"
#include "core/frame/water/swell.h"
#include "core/frame/water/water_data.h"
#include "editor_state.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "system/render/editor_render_hooks.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

namespace {

struct WorldCardHead {
    const char* title;
    EditorIcon  icon;
    const char* step;  ///< The text of the undo step. The history keeps the pointer, so it must be static.
};

template <typename S, typename Fn>
void worldCard(CardContext& card, const WorldCardHead& head, const S& live, Fn rows) {
    if (beginComponentCard(head.title, head.icon, true)) {
        S value = live;
        const RowSources slots{card.resources(), card.ec.previews, card.state().shell.toasts, nullptr, {}};
        Rows<S>          edited(value, {}, &slots);
        rows(edited);
        if (edited.changed()) EditorActions::setSceneValue(card.ec, value, head.step);
    }
    endComponentCard();
}

bool pickHdr(std::string& path, FilePicker& picker) {
    FilePicker::Options options;
    options.title      = "Pick Environment HDR";
    options.root       = Roots::projectRoot();
    options.extensions = {std::string(HDR_EXTENSION)};
    return picker.pathRow(path, options);
}

void drawEnvironmentCard(CardContext& card, const Environment& env) {
    const EditorIcon world = EditorIcon::SpaceWorld;
    worldCard(card, {"Environment", world, "Edit Environment"}, env, [&](Rows<Environment>& c) {
        c.nested<&Environment::sky>([&](Rows<SkySettings>& sky) {
            const auto browse = [&](std::string& path, const FieldInfo&, MixedParts) {
                return pickHdr(path, card.memory.environmentHdr);
            };
            sky.rowWith<&SkySettings::hdrPath>(browse);
            sky.row<&SkySettings::showSkybox>();
            sky.slider<&SkySettings::intensity>();
        });
    });
}

void drawProceduralSkyCard(CardContext& card, const Environment& env) {
    const EditorIcon sun = EditorIcon::LightDir;
    worldCard(card, {"Procedural Sky", sun, "Edit Procedural Sky"}, env, [&](Rows<Environment>& c) {
        const bool on = c.value().sky.procedural;
        c.nested<&Environment::sky>([&](Rows<SkySettings>& sky) {
            sky.row<&SkySettings::procedural>();
            ImGui::BeginDisabled(!on);
            sky.slider<&SkySettings::sunElevation>("%.0f deg");
            sky.slider<&SkySettings::sunAzimuth>("%.0f deg");
            sky.row<&SkySettings::lightColor>();
            sky.slider<&SkySettings::lightIntensity>();
            ImGui::EndDisabled();
        });
        c.more([&] {
            ImGui::BeginDisabled(!on);
            c.nested<&Environment::sky>([&](Rows<SkySettings>& sky) {
                sky.slider<&SkySettings::mie>();
                sky.slider<&SkySettings::sunDiscIntensity>("%.1f");
            });
            c.nested<&Environment::night>([&](Rows<NightSkySettings>& night) {
                night.row<&NightSkySettings::radiance>("%.3f");
                night.slider<&NightSkySettings::moonIntensity>("%.1f");
                night.row<&NightSkySettings::moonlightColor>();
                night.slider<&NightSkySettings::moonlightIntensity>();
            });
            ImGui::EndDisabled();
        });
    });
}

bool pickWeather(WeatherSettings& weather) {
    using Presets = Reflect::EnumNames<WeatherPreset>;
    const std::optional<WeatherPreset> now = weather.preset();
    if (!beginCombo("##preset", now ? Reflect::enumName(*now) : "Your own")) return false;
    bool picked = false;
    for (size_t i = 0; i < Presets::count; ++i) {
        const auto preset = static_cast<WeatherPreset>(i);
        if (!ImGui::Selectable(Presets::values[i], now == preset)) continue;
        weather.set(preset);
        picked = true;
    }
    ImGui::EndCombo();
    return picked;
}

void drawWeatherCard(CardContext& card, const Environment& env) {
    worldCard(card, {"Weather", EditorIcon::Fog, "Edit Weather"}, env, [&](Rows<Environment>& c) {
        c.rowWith<&Environment::weather>([](WeatherSettings& weather, const FieldInfo&, MixedParts) { return pickWeather(weather); });
        c.nested<&Environment::weather>([&](Rows<WeatherSettings>& weather) {
            weather.row<&WeatherSettings::clouds>();
            weather.row<&WeatherSettings::fog>();
            weather.row<&WeatherSettings::rain>();
            weather.row<&WeatherSettings::snow>();
            weather.slider<&WeatherSettings::snowDepth>("%.2f m");
            weather.row<&WeatherSettings::ice>();
            weather.row<&WeatherSettings::lightning>();
            weather.slider<&WeatherSettings::windSpeed>("%.1f m/s");
            weather.row<&WeatherSettings::windDirection>("%.0f deg");
            weather.row<&WeatherSettings::gusts>();
        });
        // The fold gives its rows ids of their own, as both structs have a fog, a rain and a snow.
        if (beginFold("Changes by itself", false)) {
            c.nested<&Environment::weatherChances>([](Rows<WeatherChances>& chances) {
                chances.row<&WeatherChances::minutes>("%.1f min");
                ImGui::BeginDisabled(chances.value().minutes <= 0.0f);
                chances.row<&WeatherChances::clear>();
                chances.row<&WeatherChances::cloudy>();
                chances.row<&WeatherChances::fog>();
                chances.row<&WeatherChances::rain>();
                chances.row<&WeatherChances::storm>();
                chances.row<&WeatherChances::hurricane>();
                chances.row<&WeatherChances::snow>();
                chances.row<&WeatherChances::blizzard>();
                chances.row<&WeatherChances::sandstorm>();
                ImGui::EndDisabled();
            });
            endFold();
        }
        c.more([&] {
            c.nested<&Environment::weather>([&](Rows<WeatherSettings>& weather) {
                ImGui::BeginDisabled(weather.value().fog <= 0.0f);
                weather.row<&WeatherSettings::fogHeight>("%.1f m");
                weather.row<&WeatherSettings::fogFalloff>("%.1f m");
                weather.row<&WeatherSettings::fogIndoors>();
                weather.row<&WeatherSettings::fogColor>();
                ImGui::EndDisabled();
                weather.row<&WeatherSettings::changeSeconds>("%.0f s");
            });
        });
    });
}

void drawAcousticsCard(CardContext& card, const Environment& env) {
    worldCard(card, {"Acoustics", EditorIcon::Listener, "Edit Acoustics"}, env, [&](Rows<Environment>& c) {
        c.nested<&Environment::acoustics>([&](Rows<AcousticsSettings>& acoustics) {
            acoustics.row<&AcousticsSettings::enabled>();
            ImGui::BeginDisabled(!acoustics.value().enabled);
            acoustics.slider<&AcousticsSettings::reverb>();
            ImGui::EndDisabled();
            acoustics.slider<&AcousticsSettings::weather>();
        });
    });
}

void noteWaveHeight(CardContext& card) {
    int surfaces = 0;
    card.scene().forEach<Water>([&](EntityId, const Water& water) {
        if (water.waves > 0.0f) ++surfaces;
    });
    if (surfaces == 0) {
        cardNote(Note::Info, "No water takes a share of these waves.");
        return;
    }
    // There is no swell when the wind makes no waves.
    const WaterData* water = card.scene().findState<WaterData>();
    const SwellMoment* moment = water ? water->waves().surface.swell.get() : nullptr;
    const float height = moment ? moment->swell().significantHeight() : 0.0f;
    ImGui::TextDisabled("Significant wave height %.2f m.", height);
}

void drawWavesCard(CardContext& card, const Environment& env) {
    worldCard(card, {"Waves", EditorIcon::Water, "Edit Waves"}, env, [&](Rows<Environment>& c) {
        c.nested<&Environment::waves>([&](Rows<WaveSettings>& waves) {
            waves.nested<&WaveSettings::shape>([&](Rows<WaveShape>& shape) {
                shape.row<&WaveShape::windSpeed>("%.1f m/s");
                shape.row<&WaveShape::windDirection>("%.0f deg");
                shape.row<&WaveShape::fetch>("%.1f km");
                shape.row<&WaveShape::depth>("%.1f m");
                shape.row<&WaveShape::spread>();
                shape.row<&WaveShape::choppiness>();
                shape.row<&WaveShape::heightScale>();
            });
        });
        noteWaveHeight(card);
        c.more([&] {
            c.nested<&Environment::waves>([&](Rows<WaveSettings>& waves) {
                waves.nested<&WaveSettings::shape>([&](Rows<WaveShape>& shape) {
                    shape.row<&WaveShape::minWavelength>("%.2f m");
                    shape.row<&WaveShape::maxWavelength>("%.1f m");
                    shape.row<&WaveShape::seed>();
                });
                waves.row<&WaveSettings::calmCenter>("%.1f m");
                waves.row<&WaveSettings::calmRadius>("%.1f m");
                waves.row<&WaveSettings::stillRadius>("%.1f m");
            });
        });
    });
}

void drawBakedLightCard(CardContext& card, const Environment& env) {
    worldCard(card, {"Baked Light", EditorIcon::LightPoint, "Edit Baked Light"}, env, [&](Rows<Environment>& c) {
        c.nested<&Environment::bakedLight>([&](Rows<BakedLightSettings>& baked) {
            baked.slider<&BakedLightSettings::detail>("%.0f texels/m");
        });
        const BakedLightSize size = card.ec.hooks.bakedLight();
        if (size.pages == 0) return;
        constexpr float MB = 1024.0f * 1024.0f;
        ImGui::TextDisabled("%u lightmap pages at %g texels/m, %.0f MB.", size.pages, size.detail, static_cast<float>(size.bytes) / MB);
    });
}

} // namespace

void drawWorldCards(CardContext& card) {
    const Environment& env = card.scene().environment();
    drawEnvironmentCard(card, env);
    drawProceduralSkyCard(card, env);
    drawWeatherCard(card, env);
    drawAcousticsCard(card, env);
    drawWavesCard(card, env);
    drawBakedLightCard(card, env);

    const PhysicsSettings& physics = card.scene().physics();
    worldCard(card, {"Physics", EditorIcon::Weight, "Edit Physics"}, physics, [&](Rows<PhysicsSettings>& c) {
        c.row<&PhysicsSettings::gravity>();
        c.row<&PhysicsSettings::subSteps>();
    });
}

} // namespace Vkm::Engine
