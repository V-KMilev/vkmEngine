#include "system/ui/ui_settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/named_value.h"
#include "core/frame_context.h"
#include "core/graphics.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/scene.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_stats.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_toggle.h"
#include "io/project/project.h"
#include "io/project/render_settings.h"
#include "system/ui/stats_window.h"
#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

namespace {

using Choice = UISetting::Choice;

constexpr float YES_FROM = 0.5f;  ///< A yes-or-no choice reads as yes from halfway between its no, 0, and its yes, 1.
constexpr float PERCENT  = 100.0f;
constexpr float NO_STEP  = -1.0f;  ///< Shown by a choice whose value is none of its steps.

constexpr const char* NONE  = "\xE2\x80\x93";  ///< An en dash, for no cap and no key.
constexpr const char* TIMES = "\xC3\x97";

constexpr size_t TIERS = static_cast<size_t>(GraphicsPreset::Count);

constexpr Platform::WindowMode WINDOW_MODES[] = {
    Platform::WindowMode::Windowed,
    Platform::WindowMode::Fullscreen,
    Platform::WindowMode::Borderless,
};  ///< By the value of Choice::Fullscreen.
static_assert(std::size(WINDOW_MODES) == static_cast<size_t>(Platform::WindowMode::Count));

// The place among @p count steps that a control's @p value stands for; none out of range.
std::optional<size_t> placeOf(float value, size_t count) {
    const long place = std::lround(value);
    if (place < 0 || static_cast<size_t>(place) >= count) return std::nullopt;
    return static_cast<size_t>(place);
}

void set(bool& field, float value) { field = value >= YES_FROM; }
void set(float& field, float value) { field = value; }

// A choice that always has a value: PlayerSettings' member @p Field.
template <auto Field>
float ownShown(FrameContext& ctx, const std::string&) { return static_cast<float>(ctx.player.settings().*Field); }

template <auto Field>
void chooseOwn(PlayerSettings& chosen, const std::string&, float value) { set(chosen.*Field, value); }

RenderSettings drawn(const FrameContext& ctx) { return ctx.graphics.drawnWith(ctx.player.settings().graphics); }

// An effect, by RenderSettings' member and by the player's choice of it.
template <auto Field>
float effectShown(FrameContext& ctx, const std::string&) { return drawn(ctx).*Field ? 1.0f : 0.0f; }

template <auto Field>
void chooseEffect(PlayerSettings& chosen, const std::string&, float value) { chosen.graphics.*Field = value >= YES_FROM; }

// An amount, by its place in the @p Steps that the renderer takes.
template <const auto& Steps, auto Field>
float stepShown(FrameContext& ctx, const std::string&) {
    const auto step = std::find(std::begin(Steps), std::end(Steps), drawn(ctx).*Field);
    return step != std::end(Steps) ? static_cast<float>(step - std::begin(Steps)) : NO_STEP;
}

template <const auto& Steps, auto Field>
void chooseStep(PlayerSettings& chosen, const std::string&, float value) {
    if (const std::optional<size_t> place = placeOf(value, std::size(Steps))) chosen.graphics.*Field = Steps[*place];
}

float volumeShown(FrameContext& ctx, const std::string& bus) {
    return bus.empty() ? ctx.player.settings().volume : ctx.player.busVolume(ctx.project, bus);
}

void chooseVolume(PlayerSettings& chosen, const std::string& bus, float value) {
    if (bus.empty()) chosen.volume = value;
    else setNamed(chosen.buses, bus, value);
}

float fieldOfViewShown(FrameContext& ctx, const std::string&) {
    const Camera* lens = ctx.scene.tryGet<Camera>(ctx.camera.of(ctx.scene));
    return glm::degrees(ctx.player.settings().fieldOfView.value_or(lens ? lens->fovY : Camera{}.fovY));
}

void chooseFieldOfView(PlayerSettings& chosen, const std::string&, float value) { chosen.fieldOfView = glm::radians(value); }

float qualityShown(FrameContext& ctx, const std::string&) {
    const std::optional<GraphicsPreset> tier = ctx.graphics.quality(ctx.player.settings().graphics);
    return tier ? static_cast<float>(*tier) : NO_STEP;
}

void chooseQuality(PlayerSettings& chosen, const std::string&, float value) {
    if (const std::optional<size_t> tier = placeOf(value, TIERS)) chosen.graphics.setQuality(static_cast<GraphicsPreset>(*tier));
}

float filteringShown(FrameContext& ctx, const std::string&) { return static_cast<float>(drawn(ctx).textureAnisotropy); }

void chooseFiltering(PlayerSettings& chosen, const std::string&, float value) {
    chosen.graphics.textureAnisotropy = static_cast<uint32_t>(std::max(1L, std::lround(value)));
}

float renderScaleShown(FrameContext& ctx, const std::string&) { return drawn(ctx).renderScale * PERCENT; }

void chooseRenderScale(PlayerSettings& chosen, const std::string&, float value) {
    chosen.graphics.renderScale = std::clamp(value / PERCENT, RenderSettings::MIN_RENDER_SCALE, RenderSettings::MAX_RENDER_SCALE);
}

// Shown from the player's choice once made, else from the window as it is; so is vsync.
float fullscreenShown(FrameContext& ctx, const std::string&) {
    const Platform::WindowMode open = ctx.window ? ctx.window->mode() : Platform::WindowMode::Windowed;
    const Platform::WindowMode mode = ctx.player.settings().window.mode.value_or(open);
    return static_cast<float>(std::find(std::begin(WINDOW_MODES), std::end(WINDOW_MODES), mode) - std::begin(WINDOW_MODES));
}

void chooseFullscreen(PlayerSettings& chosen, const std::string&, float value) {
    if (const std::optional<size_t> place = placeOf(value, std::size(WINDOW_MODES))) chosen.window.mode = WINDOW_MODES[*place];
}

float vsyncShown(FrameContext& ctx, const std::string&) {
    return ctx.player.settings().window.vsync.value_or(ctx.window && ctx.window->vsync()) ? 1.0f : 0.0f;
}

void chooseVSync(PlayerSettings& chosen, const std::string&, float value) { chosen.window.vsync = value >= YES_FROM; }

float frameCapShown(FrameContext& ctx, const std::string&) {
    return static_cast<float>(ctx.player.settings().window.frameCap.value_or(0));
}

void chooseFrameCap(PlayerSettings& chosen, const std::string&, float value) {
    chosen.window.frameCap = static_cast<int>(std::lround(value));
}

float gameShown(FrameContext& ctx, const std::string& name) { return ctx.player.choice(ctx.project, name); }

void chooseGame(PlayerSettings& chosen, const std::string& name, float value) { setNamed(chosen.choices, name, value); }

// How a control shows one of the player's choices and sets it.
struct Row {
    Choice choice;
    float (*shown)(FrameContext& ctx, const std::string& name);
    void (*choose)(PlayerSettings& chosen, const std::string& name, float value);
    const char* unit     = nullptr;  ///< What a quantity's readout ends with; null for a choice that shows itself.
    int         decimals = 0;        ///< Of the readout.
    float       times    = 1.0f;     ///< What the readout shows for a value of 1.
};

// In Choice's order.
constexpr Row ROWS[] = {
    {Choice::Volume, volumeShown, chooseVolume, "%", 0, PERCENT},
    {Choice::MouseSensitivity, ownShown<&PlayerSettings::mouseSensitivity>, chooseOwn<&PlayerSettings::mouseSensitivity>, TIMES, 2},
    {Choice::InvertY, ownShown<&PlayerSettings::invertY>, chooseOwn<&PlayerSettings::invertY>},
    {Choice::FieldOfView, fieldOfViewShown, chooseFieldOfView, "\xC2\xB0"},
    {Choice::Quality, qualityShown, chooseQuality},
    {
        Choice::Shadows,
        stepShown<RenderSettings::SHADOW_RESOLUTIONS, &RenderSettings::shadowResolution>,
        chooseStep<RenderSettings::SHADOW_RESOLUTIONS, &GraphicsChoices::shadowResolution>
    },
    {Choice::SoftShadows, effectShown<&RenderSettings::softShadows>, chooseEffect<&GraphicsChoices::softShadows>},
    {
        Choice::AntiAliasing,
        stepShown<RenderSettings::MSAA_SAMPLE_COUNTS, &RenderSettings::msaaSamples>,
        chooseStep<RenderSettings::MSAA_SAMPLE_COUNTS, &GraphicsChoices::msaaSamples>
    },
    {Choice::TextureFiltering, filteringShown, chooseFiltering, TIMES},
    {Choice::AmbientOcclusion, effectShown<&RenderSettings::gtao>, chooseEffect<&GraphicsChoices::gtao>},
    {Choice::Reflections, effectShown<&RenderSettings::ssr>, chooseEffect<&GraphicsChoices::ssr>},
    {Choice::Bloom, effectShown<&RenderSettings::bloom>, chooseEffect<&GraphicsChoices::bloom>},
    {Choice::RenderScale, renderScaleShown, chooseRenderScale, "%"},
    {Choice::Fullscreen, fullscreenShown, chooseFullscreen},
    {Choice::VSync, vsyncShown, chooseVSync},
    {Choice::FrameCap, frameCapShown, chooseFrameCap, " FPS"},
    {Choice::ShowStats, ownShown<&PlayerSettings::showStats>, chooseOwn<&PlayerSettings::showStats>},
    {Choice::Game, gameShown, chooseGame},
};

constexpr bool inOrder() {
    for (size_t at = 0; at < std::size(ROWS); ++at) {
        if (static_cast<size_t>(ROWS[at].choice) != at) return false;
    }
    return std::size(ROWS) == static_cast<size_t>(Choice::Count);
}
static_assert(inOrder());

const Row& rowOf(const UISetting& setting) { return ROWS[static_cast<size_t>(setting.choice)]; }

// Whether the project lists what @p setting names; one with no name is the engine's own.
bool isListed(const Project& project, const UISetting& setting) {
    if (setting.choice == Choice::Game) return findNamed(project.choices, setting.name) != nullptr;
    if (setting.choice != Choice::Volume || setting.name.empty()) return true;
    const std::vector<std::string>& buses = project.soundBuses;
    return std::find(buses.begin(), buses.end(), setting.name) != buses.end();
}

// A quantity's option as its number; for the frame cap, one that reads as no number is no cap.
std::optional<float> numberIn(Choice choice, const std::string& option) {
    char* end = nullptr;
    const float number = std::strtof(option.c_str(), &end);
    if (end != option.c_str() && std::isfinite(number)) return number;
    if (choice == Choice::FrameCap) return 0.0f;
    return std::nullopt;
}

// A quantity's option nearest the value, where an option that reads as no number is never it; Quality's option past the tiers, such as "Custom", while no tier matches.
int optionFor(const UIChoice& control, const Row& row, float value) {
    const bool custom = row.choice == Choice::Quality && value == NO_STEP && control.options.size() > TIERS;
    if (custom) return static_cast<int>(TIERS);
    if (!row.unit) return static_cast<int>(std::lround(value));
    int   nearest = -1;
    float gap     = 0.0f;
    for (size_t at = 0; at < control.options.size(); ++at) {
        const std::optional<float> number = numberIn(row.choice, control.options[at]);
        if (!number || (nearest >= 0 && std::abs(*number - value) >= gap)) continue;
        nearest = static_cast<int>(at);
        gap     = std::abs(*number - value);
    }
    return nearest;
}

std::optional<float> valueIn(const Scene& scene, EntityId control, const Row& row) {
    if (const UISlider* slider = scene.tryGet<UISlider>(control)) return slider->value;
    if (const UIToggle* toggle = scene.tryGet<UIToggle>(control)) return toggle->on ? 1.0f : 0.0f;
    const UIChoice* steps = scene.tryGet<UIChoice>(control);
    const size_t    index = steps ? static_cast<size_t>(steps->index) : 0;
    if (!steps || steps->index < 0 || index >= steps->options.size()) return std::nullopt;
    if (!row.unit) return static_cast<float>(index);
    return numberIn(row.choice, steps->options[index]);
}

std::string readoutOf(const Row& row, float value) {
    if (row.choice == Choice::FrameCap && value <= 0.0f) return NONE;
    char shown[16] = "";
    std::snprintf(shown, sizeof(shown), "%.*f%s", row.decimals, static_cast<double>(value * row.times), row.unit);
    return shown;
}

void showChoice(FrameContext& ctx, EntityId entity, const UISetting& setting) {
    Scene& scene = ctx.scene;
    const Row& row = rowOf(setting);
    const float value = row.shown(ctx, setting.name);
    // A held slider stays where the player drags it: the choice gives the value back rounded, which would read as another change in every frame.
    const UIButton* track = scene.tryGet<UIButton>(entity);
    UISlider* slider = scene.tryGet<UISlider>(entity);
    if (slider && !(track && track->held)) slider->value = value;
    if (UIToggle* toggle = scene.tryGet<UIToggle>(entity)) toggle->on = value >= YES_FROM;
    if (UIChoice* steps = scene.tryGet<UIChoice>(entity)) steps->index = optionFor(*steps, row, value);
    if (row.unit) setText(scene, setting.readout, readoutOf(row, value));
}

void showKey(FrameContext& ctx, EntityId entity, const UIKeyBinding& key) {
    const std::string name = ctx.input.keyName(key.action, key.scale);
    const bool waits = ctx.input.rebinding(key.action, key.scale);
    setText(ctx.scene, entity, waits ? key.prompt : (name.empty() ? NONE : name));
}

void showStats(FrameContext& ctx, EntityId entity, const UIStats& asked, const StatsWindow& stats) {
    // Into the text's own string, which keeps its room from frame to frame.
    if (UIText* text = ctx.scene.tryGet<UIText>(entity)) stats.write(asked.reads, asked.stacked, text->text);
}

} // namespace

void showSettings(FrameContext& ctx, EntityId entity, const StatsWindow& stats) {
    const Scene& scene = ctx.scene;
    if (const UISetting* setting = scene.tryGet<UISetting>(entity)) showChoice(ctx, entity, *setting);
    if (const UIKeyBinding* key = scene.tryGet<UIKeyBinding>(entity)) showKey(ctx, entity, *key);
    if (const UIStats* asked = scene.tryGet<UIStats>(entity)) showStats(ctx, entity, *asked, stats);
}

bool hiddenByChoice(const FrameContext& ctx, EntityId entity) {
    return !ctx.player.settings().showStats && ctx.scene.has<UIStats>(entity);
}

void chooseFrom(FrameContext& ctx, EntityId control) {
    const UISetting* setting = ctx.scene.tryGet<UISetting>(control);
    if (!setting || !isListed(ctx.project, *setting)) return;
    const Row& row = rowOf(*setting);
    const std::optional<float> value = valueIn(ctx.scene, control, row);
    if (!value) return;
    PlayerSettings chosen = ctx.player.settings();
    row.choose(chosen, setting->name, *value);
    ctx.player.set(std::move(chosen));
}

} // namespace Vkm::Engine
