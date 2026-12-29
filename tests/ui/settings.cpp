// A settings screen without code: controls tied to the player's choices, and buttons that rebind a key.

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/named_value.h"
#include "base/reflect/reflect.h"
#include "core/graphics.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_toggle.h"
#include "io/json/own_file.h"
#include "io/project/project.h"
#include "io/project/render_settings.h"

#include "harness/check.h"
#include "harness/player.h"
#include "harness/scratch.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

using Choice = UISetting::Choice;

const std::vector<std::string> TIER_NAMES = {"PERFORMANCE", "LOW", "MEDIUM", "HIGH", "MAX"};

EntityId tied(Scene& scene, EntityId control, Choice choice) {
    scene.add(control, UISetting{choice});
    return control;
}

const std::string& textOf(Scene& scene, EntityId entity) { return scene.get<UIText>(entity).text; }

} // namespace

TEST("each control of a settings screen shows what the player chose, a quantity in its unit too, and a click chooses anew") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.frame.project.soundBuses      = {"Effects", "Music"};
    screen.frame.project.defaultSoundBus = "Effects";
    screen.frame.project.choices         = {{"Crosshair", 2.0f}, {"Ghosts", 1.0f}};
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    scene.add(eye, Camera{}).fovY = glm::radians(70.0f);

    const EntityId canvas = UI::canvas(scene, "Settings");
    float y = 0.0f;
    const auto next = [&](float width) {
        y += 50.0f;
        return topLeft({100.0f, y}, {width, 40.0f});
    };
    const auto named = [&](EntityId control, Choice choice, const char* name) {
        const EntityId readout = UI::text(scene, control, topLeft({420.0f, 0.0f}, {200.0f, 40.0f}), "");
        scene.add(control, UISetting{choice, readout, name});
        return control;
    };
    const auto slider = [&](Choice choice, float low, float high, const char* name = "") {
        return named(UI::slider(scene, canvas, next(400.0f), low, high, low), choice, name);
    };
    const auto toggle = [&](Choice choice, const char* name = "") {
        return named(UI::toggle(scene, canvas, next(80.0f), false), choice, name);
    };
    const auto steps = [&](Choice choice, std::vector<std::string> options, const char* name = "") {
        return named(UI::choice(scene, canvas, next(400.0f), std::move(options), 0), choice, name);
    };
    const EntityId master    = slider(Choice::Volume, 0.0f, 1.0f);
    const EntityId music     = slider(Choice::Volume, 0.0f, 1.0f, "Music");
    const EntityId effects   = slider(Choice::Volume, 0.0f, 1.0f, "Effects");
    const EntityId radio     = slider(Choice::Volume, 0.0f, 1.0f, "Radio");
    const EntityId mouse     = slider(Choice::MouseSensitivity, 0.2f, 2.0f);
    const EntityId scale     = slider(Choice::RenderScale, 50.0f, 100.0f);
    const EntityId filtering = slider(Choice::TextureFiltering, 1.0f, 16.0f);
    const EntityId vsync     = toggle(Choice::VSync);
    const EntityId invert    = toggle(Choice::InvertY);
    const EntityId ghosts    = toggle(Choice::Game, "Ghosts");
    const EntityId weather   = toggle(Choice::Game, "Weather");
    const EntityId quality   = steps(Choice::Quality, TIER_NAMES);
    const EntityId fov       = steps(Choice::FieldOfView, {"60", "75", "90", "WIDE"});
    const EntityId cap       = steps(Choice::FrameCap, {"30", "60", "144", "NONE"});
    const EntityId crosshair = steps(Choice::Game, {"TICKS", "DOT", "RING"}, "Crosshair");
    const EntityId window    = steps(Choice::Fullscreen, {"WINDOW", "FULLSCREEN", "BORDERLESS"});
    const EntityId filling   = toggle(Choice::Fullscreen);
    // One with no readout leaves its own text alone.
    const EntityId bare = UI::slider(scene, canvas, next(400.0f), 0.0f, 1.0f, 0.0f);
    scene.add(bare, UIText{}).text = "QUIET";
    tied(scene, bare, Choice::Volume);

    // What the control itself shows, then its readout.
    const auto shown = [&](EntityId control) {
        std::string text;
        if (const UISlider* held = scene.tryGet<UISlider>(control)) {
            char value[16];
            std::snprintf(value, sizeof(value), "%g", static_cast<double>(held->value));
            text = value;
        }
        if (const UIToggle* held = scene.tryGet<UIToggle>(control)) text = held->on ? "ON" : "OFF";
        if (const UIChoice* held = scene.tryGet<UIChoice>(control)) text = held->options.at(static_cast<size_t>(held->index));
        const std::string& readout = textOf(scene, scene.get<UISetting>(control).readout);
        return readout.empty() ? text : text + " " + readout;
    };
    struct Row {
        const char* name;
        EntityId    control;
        const char* shows;
    };
    const auto check = [&](const std::vector<Row>& rows) {
        screen.show();
        for (const Row& row : rows) {
            std::printf("  %s\n", row.name);
            CHECK(shown(row.control) == row.shows);
        }
        CHECK(textOf(scene, bare) == "QUIET");
    };

    PlayerStore& player = screen.frame.player;
    choose(player, [](PlayerSettings& chosen) {
        chosen.volume           = 0.25f;
        chosen.buses            = {{"Music", 0.5f}};
        chosen.mouseSensitivity = 1.25f;
    });
    player.setQuality(GraphicsPreset::Max);
    check({
        {"master",    master,    "0.25 25%"},
        {"music",     music,     "0.5 50%"},
        {"effects",   effects,   "1 100%"},
        {"radio",     radio,     "1 100%"},
        {"mouse",     mouse,     "1.25 1.25\xC3\x97"},
        {"scale",     scale,     "100 100%"},
        {"filtering", filtering, "16 16\xC3\x97"},
        {"vsync",     vsync,     "OFF"},
        {"invert",    invert,    "OFF"},
        {"ghosts",    ghosts,    "ON"},
        {"weather",   weather,   "OFF"},
        {"quality",   quality,   "MAX"},
        {"fov",       fov,       "75 70\xC2\xB0"},
        {"cap",       cap,       "NONE \xE2\x80\x93"},
        {"crosshair", crosshair, "RING"},
        {"window",    window,    "WINDOW"},
        {"filling",   filling,   "OFF"},
    });

    for (const EntityId control : {master, effects, radio}) {
        const UIRect track = screen.rectOf(control);
        screen.click(track.pos + glm::vec2(track.size.x * 0.75f, track.size.y * 0.5f));
    }
    for (const EntityId control : {vsync, invert, ghosts, weather}) screen.click(screen.middleOf(control));
    for (const EntityId control : {quality, cap, crosshair}) screen.click(screen.middleOf(scene.get<UIChoice>(control).back));
    for (const EntityId control : {fov, window, window}) screen.click(screen.middleOf(scene.get<UIChoice>(control).next));
    // What the project does not list stays as it was.
    check({
        {"master",    master,    "0.75 75%"},
        {"music",     music,     "0.5 50%"},
        {"effects",   effects,   "0.75 75%"},
        {"radio",     radio,     "1 100%"},
        {"vsync",     vsync,     "ON"},
        {"invert",    invert,    "ON"},
        {"ghosts",    ghosts,    "OFF"},
        {"weather",   weather,   "OFF"},
        {"quality",   quality,   "HIGH"},
        {"fov",       fov,       "90 90\xC2\xB0"},
        {"cap",       cap,       "144 144 FPS"},
        {"crosshair", crosshair, "DOT"},
        {"window",    window,    "BORDERLESS"},
        {"filling",   filling,   "ON"},
    });
    const PlayerSettings& chosen = player.settings();
    CHECK(chosen.volume == 0.75f);
    CHECK(Reflect::same(chosen.buses, {{"Music", 0.5f}, {"Effects", 0.75f}}));
    CHECK(chosen.window.mode == WindowMode::Borderless);
    CHECK(chosen.window.vsync == true);
    CHECK(chosen.invertY);
    CHECK(Reflect::same(chosen.choices, {{"Ghosts", 0.0f}, {"Crosshair", 1.0f}}));
    CHECK(chosen.graphics.quality == GraphicsPreset::High);
    CHECK_NEAR(chosen.fieldOfView.value_or(0.0f), glm::radians(90.0f), 1e-6f);
    CHECK(chosen.window.frameCap == 144);
    // Read in every frame, warned of once.
    CHECK(countInLog("The project lists no sound bus 'Radio'") == 1);
    CHECK(countInLog("The project lists no choice 'Weather'") == 1);

    // An option that is no number is no cap, and no field of view.
    for (const EntityId control : {cap, fov}) screen.click(screen.middleOf(scene.get<UIChoice>(control).next));
    check({
        {"cap", cap, "NONE \xE2\x80\x93"},
        {"fov", fov, "90 90\xC2\xB0"},
    });
    CHECK(chosen.window.frameCap == 0);

    // What the game chooses shows at once, and is no change by the player.
    const size_t changes = screen.values.size();
    player.setQuality(GraphicsPreset::Low);
    choose(player, [](PlayerSettings& settings) {
        settings.volume           = 0.5f;
        settings.mouseSensitivity = 0.5f;
    });
    check({
        {"master",  master,  "0.5 50%"},
        {"mouse",   mouse,   "0.5 0.50\xC3\x97"},
        {"quality", quality, "LOW"},
    });
    CHECK(screen.values.size() == changes);
}

TEST("the graphics options show what the frame is drawn with and a click changes it, and the quality shows its option past the tiers while they match none") {
    Screen screen;
    Scene& scene = screen.scene();
    PlayerStore& player = screen.frame.player;
    const EntityId canvas = UI::canvas(scene, "Graphics");
    float y = 0.0f;
    const auto choice = [&](Choice setting, std::vector<std::string> options) {
        y += 60.0f;
        return tied(scene, UI::choice(scene, canvas, topLeft({100.0f, y}, {400.0f, 40.0f}), std::move(options), 0), setting);
    };
    const auto back = [&](EntityId control) { screen.click(screen.middleOf(scene.get<UIChoice>(control).back)); };
    const auto index = [&](EntityId control) { return scene.get<UIChoice>(control).index; };

    std::vector<std::string> tiers = TIER_NAMES;
    tiers.push_back("CUSTOM");
    const EntityId quality   = choice(Choice::Quality, tiers);
    const EntityId shadows   = choice(Choice::Shadows, {"LOW", "MEDIUM", "HIGH"});
    const EntityId soft      = choice(Choice::SoftShadows, {"OFF", "ON"});
    const EntityId smoothing = choice(Choice::AntiAliasing, {"OFF", "2X", "4X", "8X"});
    const EntityId filtering = choice(Choice::TextureFiltering, {"4\xC3\x97", "8\xC3\x97", "16\xC3\x97"});
    const EntityId shading   = choice(Choice::AmbientOcclusion, {"OFF", "ON"});
    const EntityId mirrors   = choice(Choice::Reflections, {"OFF", "ON"});
    const EntityId glow      = choice(Choice::Bloom, {"OFF", "ON"});
    const EntityId scale     = choice(Choice::RenderScale, {"50%", "67%", "100%"});

    player.setQuality(GraphicsPreset::Max);
    screen.show();
    CHECK(index(quality) == 4);
    CHECK(index(shadows) == 2);
    CHECK(index(soft) == 1);
    CHECK(index(smoothing) == 2);
    CHECK(index(filtering) == 2);
    CHECK(index(shading) == 1);
    CHECK(index(mirrors) == 1);
    CHECK(index(glow) == 1);
    CHECK(index(scale) == 2);

    for (const EntityId control : {shadows, soft, smoothing, filtering, shading, mirrors, glow, scale}) back(control);
    const RenderSettings drawn = screen.frame.graphics.drawnWith(player.settings().graphics);
    CHECK(drawn.shadowResolution == 2048);
    CHECK(!drawn.softShadows);
    CHECK(drawn.msaaSamples == 2);
    CHECK(drawn.textureAnisotropy == 8);
    CHECK(!drawn.gtao);
    CHECK(!drawn.ssr);
    CHECK(!drawn.bloom);
    CHECK_NEAR(drawn.renderScale, 0.67f, 1e-6f);
    CHECK(index(quality) == 5);

    // A tier puts every option back, and they show it.
    back(quality);
    CHECK(player.settings().graphics.quality == GraphicsPreset::Max);
    CHECK(index(shadows) == 2);
    CHECK(index(scale) == 2);
}

TEST("a drag on a slider is heard in every frame of it, and writes the player's file once, as it is let go") {
    const std::filesystem::path file = scratch() / "settings.json";
    Screen screen;
    Scene& scene = screen.scene();
    PlayerStore& player = screen.frame.player;
    player.persistIn(file);
    const EntityId canvas = UI::canvas(scene, "Settings");
    const EntityId volume = tied(scene, UI::slider(scene, canvas, topLeft({100.0f, 100.0f}, {400.0f, 40.0f}), 0.0f, 1.0f, 0.0f), Choice::Volume);
    screen.show();
    const UIRect track = screen.rectOf(volume);
    const auto dragTo = [&](float part) {
        screen.pointAt(track.pos + glm::vec2(track.size.x * part, track.size.y * 0.5f));
        screen.show();
    };

    dragTo(0.75f);
    screen.press();
    for (const float part : {0.75f, 0.5f, 0.25f}) {
        dragTo(part);
        CHECK(player.settings().volume == part);
        CHECK(!std::filesystem::exists(file));
    }
    screen.release();
    screen.show();
    CHECK(readOwnFile<PlayerSettings>(file).volume == 0.25f);

    // Nothing more to write.
    writeText(file, "left alone");
    screen.show();
    CHECK(readText(file) == "left alone");
}

TEST("a key button shows its action's key and takes the next press for it, which nothing else hears, until the player gives up") {
    Screen screen;
    InputMap& input = screen.frame.input;
    input.setActions({
        {"Fire", {InputBinding::mouse(MouseButton::Left)}},
        {"Move/Right", {InputBinding::key(Key::D), InputBinding::key(Key::A, -1.0f)}},
        {"Jump", {InputBinding::key(Key::Space)}},
        {"Wave", {}},
        {"Menu", {InputBinding::key(Key::Escape)}},
    });
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Controls");
    const auto keyButton = [&](const char* action, float y, float side = 1.0f) {
        const EntityId button = UI::button(scene, canvas, topLeft({100.0f, y}, {300.0f, 60.0f}), "");
        scene.add(button, UIKeyBinding{action, side});
        return button;
    };
    const EntityId fire = keyButton("Fire", 100.0f);
    const EntityId left = keyButton("Move/Right", 200.0f, -1.0f);
    const EntityId jump = keyButton("Jump", 300.0f);
    const EntityId wave = keyButton("Wave", 400.0f);
    const EntityId back = UI::button(scene, canvas, topLeft({100.0f, 500.0f}, {300.0f, 60.0f}), "Back");
    const std::string j = bindingName(InputBinding::key(Key::J));
    screen.show();
    CHECK(textOf(scene, fire) == bindingName(InputBinding::mouse(MouseButton::Left)));
    CHECK(textOf(scene, left) == bindingName(InputBinding::key(Key::A)));
    CHECK(textOf(scene, wave) == "\u2013");

    // Binding the left button by a click on the button itself clicks nothing.
    screen.click(screen.middleOf(fire));
    CHECK(textOf(scene, fire) == UIKeyBinding{}.prompt);
    const size_t clicks = screen.clicks.size();
    screen.click(screen.middleOf(fire));
    CHECK(screen.clicks.size() == clicks);
    CHECK(textOf(scene, fire) == bindingName(InputBinding::mouse(MouseButton::Left)));

    screen.click(screen.middleOf(left));
    screen.mouse.setKey(Key::J, true);
    screen.show();
    CHECK(input.axis("Move/Right") == 0.0f);
    CHECK(textOf(scene, left) == j);
    screen.mouse.setKey(Key::J, false);
    screen.show();

    // Escape gives up, and the menu's action never hears it.
    screen.click(screen.middleOf(left));
    screen.mouse.setKey(Key::Escape, true);
    screen.show();
    CHECK(!input.pressed("Menu"));
    CHECK(textOf(scene, left) == j);
    screen.mouse.setKey(Key::Escape, false);
    screen.show();

    // So does hiding the button.
    screen.click(screen.middleOf(left));
    REQUIRE(textOf(scene, left) == UIKeyBinding{}.prompt);
    setHidden(scene, canvas, true);
    screen.show();
    setHidden(scene, canvas, false);
    screen.show();
    CHECK(textOf(scene, left) == j);

    // And a click elsewhere, which goes where it lands: on another key button, that one waits.
    screen.click(screen.middleOf(left));
    screen.click(screen.middleOf(back));
    CHECK(textOf(scene, left) == j);
    CHECK(screen.clicks.back().entity == back);
    screen.click(screen.middleOf(left));
    screen.click(screen.middleOf(jump));
    CHECK(textOf(scene, left) == j);
    CHECK(textOf(scene, jump) == UIKeyBinding{}.prompt);

    // A key that another button has changes places with this one's.
    screen.mouse.setKey(Key::J, true);
    screen.show();
    CHECK(textOf(scene, jump) == j);
    CHECK(textOf(scene, left) == bindingName(InputBinding::key(Key::Space)));
}
