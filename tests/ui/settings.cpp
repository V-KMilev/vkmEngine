// A settings screen without code: controls tied to the player's choices, and buttons that rebind a key.

#include <filesystem>
#include <optional>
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

TEST("a slider, a toggle and a choice tied to the player's choices show them, and the player's change sets them") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Settings");
    const auto     at     = [](float y, float width) { return topLeft({100.0f, y}, {width, 40.0f}); };

    const EntityId volume  = tied(scene, UI::slider(scene, canvas, at(100.0f, 400.0f), 0.0f, 1.0f, 0.0f), Choice::Volume);
    const EntityId vsync   = tied(scene, UI::toggle(scene, canvas, at(200.0f, 80.0f), false), Choice::VSync);
    const EntityId quality = tied(scene, UI::choice(scene, canvas, at(300.0f, 400.0f), TIER_NAMES, 0), Choice::Quality);

    PlayerStore& player = screen.frame.player;
    choose(player, [](PlayerSettings& chosen) { chosen.volume = 0.25f; });
    player.setQuality(GraphicsPreset::Medium);
    screen.show();
    CHECK(scene.get<UISlider>(volume).value == 0.25f);
    CHECK(!scene.get<UIToggle>(vsync).on);
    CHECK(scene.get<UIChoice>(quality).index == 2);

    const UIRect track = screen.rectOf(volume);
    screen.click(track.pos + glm::vec2(track.size.x * 0.75f, track.size.y * 0.5f));
    CHECK(player.settings().volume == 0.75f);
    screen.click(screen.middleOf(vsync));
    CHECK(player.settings().window.vsync == true);
    screen.click(screen.middleOf(scene.get<UIChoice>(quality).next));
    CHECK(player.settings().graphics.quality == GraphicsPreset::High);

    // What the game chooses shows at once, and is no change by the player.
    const size_t changes = screen.values.size();
    player.setQuality(GraphicsPreset::Low);
    choose(player, [](PlayerSettings& chosen) { chosen.volume = 0.5f; });
    screen.show();
    CHECK(scene.get<UIChoice>(quality).index == 1);
    CHECK(scene.get<UISlider>(volume).value == 0.5f);
    CHECK(screen.values.size() == changes);
}

TEST("a quantity's choice reads its options as numbers, and the field of view shows the active camera's until the player chooses one") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    Camera lens;
    lens.fovY = glm::radians(70.0f);
    scene.add(eye, lens);
    const EntityId canvas = UI::canvas(scene, "Settings");
    const std::vector<std::string> options = {"60", "75", "90", "WIDE"};
    const EntityId fov = tied(
        scene,
        UI::choice(scene, canvas, topLeft({100.0f, 100.0f}, {400.0f, 40.0f}), options, 0),
        Choice::FieldOfView
    );
    const UIChoice& shown = scene.get<UIChoice>(fov);

    screen.show();
    CHECK(shown.index == 1);
    screen.click(screen.middleOf(shown.next));
    const std::optional<float>& wide = screen.frame.player.settings().fieldOfView;
    REQUIRE(wide.has_value());
    CHECK_NEAR(*wide, glm::radians(90.0f), 1e-6f);

    // An option that reads as no number is never chosen, so the shown one stays the choice.
    screen.click(screen.middleOf(shown.next));
    CHECK_NEAR(*wide, glm::radians(90.0f), 1e-6f);
    CHECK(shown.index == 2);
}

TEST("a setting's readout shows its quantity in the unit and follows a change, and a setting with none writes nothing") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Settings");
    const auto     at     = [](float y, float width) { return topLeft({100.0f, y}, {width, 40.0f}); };
    const auto beside = [&](EntityId control, std::string words) {
        return UI::text(scene, control, topLeft({420.0f, 0.0f}, {200.0f, 40.0f}), std::move(words));
    };
    const auto row = [&](float y, float low, float high, Choice choice) {
        const EntityId slider = UI::slider(scene, canvas, at(y, 400.0f), low, high, low);
        scene.add(slider, UISetting{choice, beside(slider, "")});
        return slider;
    };
    const auto readout = [&](EntityId control) -> const std::string& {
        return textOf(scene, scene.get<UISetting>(control).readout);
    };
    const EntityId volume = row(100.0f, 0.0f, 1.0f, Choice::Volume);
    const EntityId mouse  = row(200.0f, 0.2f, 2.0f, Choice::MouseSensitivity);
    const EntityId fov    = row(300.0f, 60.0f, 90.0f, Choice::FieldOfView);

    // A toggle shows itself, and a control with no readout leaves its own text alone.
    const EntityId vsync = UI::toggle(scene, canvas, at(400.0f, 80.0f), false);
    scene.add(vsync, UISetting{Choice::VSync, beside(vsync, "OFF")});
    const EntityId bare = UI::slider(scene, canvas, at(500.0f, 400.0f), 0.0f, 1.0f, 0.0f);
    scene.add(bare, UIText{}).text = "QUIET";
    scene.add(bare, UISetting{Choice::Volume});

    PlayerStore& player = screen.frame.player;
    choose(player, [](PlayerSettings& chosen) {
        chosen.volume           = 0.65f;
        chosen.mouseSensitivity = 1.25f;
        chosen.fieldOfView      = glm::radians(90.0f);
    });
    screen.show();
    CHECK(readout(volume) == "65%");
    CHECK(readout(mouse) == "1.25\xC3\x97");
    CHECK(readout(fov) == "90\xC2\xB0");
    CHECK(readout(vsync) == "OFF");
    CHECK(textOf(scene, bare) == "QUIET");

    const UIRect track = screen.rectOf(volume);
    screen.click(track.pos + glm::vec2(track.size.x * 0.25f, track.size.y * 0.5f));
    CHECK(readout(volume) == "25%");
    choose(player, [](PlayerSettings& chosen) { chosen.mouseSensitivity = 0.5f; });
    screen.show();
    CHECK(readout(mouse) == "0.50\xC3\x97");
    CHECK(textOf(scene, bare) == "QUIET");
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

TEST("a volume slider shows and sets the master volume, or the volume of the bus it names, in percent, and one naming a bus the project lacks is left alone") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.frame.project.soundBuses      = {"Effects", "Music"};
    screen.frame.project.defaultSoundBus = "Effects";
    const EntityId canvas = UI::canvas(scene, "Settings");
    const auto     at     = [](float y) { return topLeft({100.0f, y}, {400.0f, 40.0f}); };
    const auto slid = [&](float y, const std::string& bus) {
        const EntityId slider  = UI::slider(scene, canvas, at(y), 0.0f, 1.0f, 0.0f);
        const EntityId readout = UI::text(scene, slider, topLeft({420.0f, 0.0f}, {200.0f, 40.0f}), "");
        scene.add(slider, UISetting{Choice::Volume, readout, bus});
        return std::make_pair(slider, readout);
    };
    const auto [music, musicReadout]     = slid(100.0f, "Music");
    const auto [effects, effectsReadout] = slid(200.0f, "Effects");
    const auto [radio, radioReadout]     = slid(300.0f, "Radio");
    const auto [master, masterReadout]   = slid(400.0f, "");

    PlayerStore& player = screen.frame.player;
    choose(player, [](PlayerSettings& chosen) {
        chosen.volume = 0.5f;
        chosen.buses  = {{"Music", 0.25f}};
    });
    screen.show();
    CHECK(scene.get<UISlider>(music).value == 0.25f);
    CHECK(scene.get<UISlider>(effects).value == 1.0f);
    CHECK(textOf(scene, musicReadout) == "25%");
    CHECK(textOf(scene, effectsReadout) == "100%");
    CHECK(textOf(scene, radioReadout) == "100%");
    CHECK(textOf(scene, masterReadout) == "50%");
    CHECK(countInLog("The project lists no sound bus 'Radio'") == 1);

    const auto press = [&](EntityId slider) {
        const UIRect track = screen.rectOf(slider);
        screen.click(track.pos + glm::vec2(track.size.x * 0.75f, track.size.y * 0.5f));
    };
    press(effects);
    press(radio);
    CHECK(Reflect::same(player.settings().buses, {{"Music", 0.25f}, {"Effects", 0.75f}}));
    CHECK(player.settings().volume == 0.5f);

    press(master);
    CHECK(player.settings().volume == 0.75f);
}

TEST("a setting of the game's own choice shows the project's value until the player picks one, and one the project lacks shows 0, sets nothing and warns once") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.frame.project.choices = {{"Crosshair", 2.0f}, {"Ghosts", 1.0f}};
    const EntityId canvas = UI::canvas(scene, "Game");
    const auto at = [](float y, float width) { return topLeft({100.0f, y}, {width, 40.0f}); };
    const auto named = [&](EntityId control, const std::string& name) {
        scene.add(control, UISetting{Choice::Game, {}, name});
        return control;
    };
    const std::vector<std::string> styles = {"TICKS", "DOT", "RING"};
    const EntityId crosshair = named(UI::choice(scene, canvas, at(100.0f, 400.0f), styles, 0), "Crosshair");
    const EntityId ghosts    = named(UI::toggle(scene, canvas, at(200.0f, 80.0f), false), "Ghosts");
    const EntityId weather   = named(UI::toggle(scene, canvas, at(300.0f, 80.0f), false), "Weather");

    screen.show();
    CHECK(scene.get<UIChoice>(crosshair).index == 2);
    CHECK(scene.get<UIToggle>(ghosts).on);
    CHECK(!scene.get<UIToggle>(weather).on);

    screen.click(screen.middleOf(scene.get<UIChoice>(crosshair).back));
    screen.click(screen.middleOf(ghosts));
    screen.click(screen.middleOf(weather));
    screen.show();
    CHECK(Reflect::same(screen.frame.player.settings().choices, {{"Crosshair", 1.0f}, {"Ghosts", 0.0f}}));
    CHECK(!scene.get<UIToggle>(weather).on);
    // Read in every frame, warned of once.
    CHECK(countInLog("The project lists no choice 'Weather'") == 1);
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
    std::filesystem::remove(file);
    screen.show();
    CHECK(!std::filesystem::exists(file));
}

TEST("a slider held still is heard once, though its choice is kept rounded, and shows the choice once it is let go") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Video");
    const EntityId cap = tied(scene, UI::slider(scene, canvas, topLeft({100.0f, 100.0f}, {400.0f, 40.0f}), 30.0f, 240.0f, 30.0f), Choice::FrameCap);
    screen.show();
    const UIRect track = screen.rectOf(cap);

    // 56.25 frames a second.
    screen.pointAt(track.pos + glm::vec2(track.size.x * 0.125f, track.size.y * 0.5f));
    screen.press();
    for (int frame = 0; frame < 3; ++frame) screen.show();
    CHECK(screen.values.size() == 1);
    CHECK(screen.frame.player.settings().window.frameCap == 56);

    screen.release();
    screen.show();
    CHECK(screen.values.size() == 1);
    CHECK(scene.get<UISlider>(cap).value == 56.0f);
}

TEST("the frame cap reads an option that is no number as no cap, quantities read out in their units, and the invert toggle turns the player's look") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Video");
    const auto at = [](float y, float width) { return topLeft({100.0f, y}, {width, 40.0f}); };
    const EntityId cap = tied(scene, UI::choice(scene, canvas, at(100.0f, 400.0f), {"30", "60", "144", "NONE"}, 0),
                              Choice::FrameCap);
    const EntityId invert = tied(scene, UI::toggle(scene, canvas, at(200.0f, 80.0f), false), Choice::InvertY);
    const auto readout = [&](float y, float low, float high, Choice choice) {
        const EntityId slider = UI::slider(scene, canvas, at(y, 400.0f), low, high, low);
        const EntityId words  = UI::text(scene, slider, topLeft({420.0f, 0.0f}, {200.0f, 40.0f}), "");
        scene.add(slider, UISetting{choice, words});
        return words;
    };
    const EntityId capRead    = readout(300.0f, 0.0f, 240.0f, Choice::FrameCap);
    const EntityId scaleRead  = readout(400.0f, 50.0f, 100.0f, Choice::RenderScale);
    const EntityId filterRead = readout(500.0f, 1.0f, 16.0f, Choice::TextureFiltering);
    const UIChoice& shown = scene.get<UIChoice>(cap);
    const PlayerSettings& chosen = screen.frame.player.settings();

    screen.show();
    CHECK(shown.index == 3);
    CHECK(textOf(scene, capRead) == "\xE2\x80\x93");
    CHECK(textOf(scene, scaleRead) == "100%");
    CHECK(textOf(scene, filterRead) == "16\xC3\x97");

    screen.click(screen.middleOf(shown.back));
    CHECK(chosen.window.frameCap == 144);
    CHECK(textOf(scene, capRead) == "144 FPS");
    screen.click(screen.middleOf(shown.next));
    CHECK(chosen.window.frameCap == 0);
    CHECK(shown.index == 3);

    CHECK(!chosen.invertY);
    screen.click(screen.middleOf(invert));
    CHECK(chosen.invertY);
}

TEST("a key button shows its action's key, and a click hands the next press to it, which neither the game nor the button hears") {
    Screen screen;
    InputMap& input = screen.frame.input;
    input.setActions({
        {"Fire", {InputBinding::mouse(MouseButton::Left)}},
        {"Move/Right", {InputBinding::key(Key::D), InputBinding::key(Key::A, -1.0f)}},
        {"Menu", {InputBinding::key(Key::Escape)}},
    });
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Controls");
    const EntityId fire   = UI::button(scene, canvas, topLeft({100.0f, 100.0f}, {300.0f, 60.0f}), "");
    const EntityId left   = UI::button(scene, canvas, topLeft({100.0f, 200.0f}, {300.0f, 60.0f}), "");
    scene.add(fire, UIKeyBinding{"Fire"});
    scene.add(left, UIKeyBinding{"Move/Right", -1.0f});
    screen.show();
    CHECK(textOf(scene, fire) == bindingName(InputBinding::mouse(MouseButton::Left)));
    CHECK(textOf(scene, left) == bindingName(InputBinding::key(Key::A)));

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
    CHECK(textOf(scene, left) == bindingName(InputBinding::key(Key::J)));
    screen.mouse.setKey(Key::J, false);
    screen.show();

    // Escape gives up, and the menu's action never hears it.
    screen.click(screen.middleOf(left));
    screen.mouse.setKey(Key::Escape, true);
    screen.show();
    CHECK(!input.pressed("Menu"));
    CHECK(textOf(scene, left) == bindingName(InputBinding::key(Key::J)));
}

TEST("a click beside the key button that waits gives up and goes where it lands, and so does hiding the button, and a key two buttons want changes places in both at once") {
    Screen screen;
    InputMap& input = screen.frame.input;
    input.setActions({
        {"Fire", {InputBinding::mouse(MouseButton::Left)}},
        {"Jump", {InputBinding::key(Key::Space)}},
        {"Reload", {InputBinding::key(Key::R)}},
        {"Wave", {}},
    });
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Controls");
    const auto keyButton = [&](const char* action, float y) {
        const EntityId button = UI::button(scene, canvas, topLeft({100.0f, y}, {300.0f, 60.0f}), "");
        scene.add(button, UIKeyBinding{action});
        return button;
    };
    const EntityId jump     = keyButton("Jump", 100.0f);
    const EntityId reload   = keyButton("Reload", 200.0f);
    const EntityId wave     = keyButton("Wave", 300.0f);
    const EntityId back     = UI::button(scene, canvas, topLeft({100.0f, 400.0f}, {300.0f, 60.0f}), "Back");
    const std::string space = bindingName(InputBinding::key(Key::Space));
    const std::string r     = bindingName(InputBinding::key(Key::R));
    screen.show();
    CHECK(textOf(scene, wave) == "\u2013");

    screen.click(screen.middleOf(jump));
    REQUIRE(textOf(scene, jump) == UIKeyBinding{}.prompt);
    screen.click(screen.middleOf(back));
    CHECK(textOf(scene, jump) == space);
    CHECK(screen.clicks.back().entity == back);
    // On another key button, that one waits.
    screen.click(screen.middleOf(jump));
    screen.click(screen.middleOf(reload));
    CHECK(textOf(scene, jump) == space);
    CHECK(textOf(scene, reload) == UIKeyBinding{}.prompt);

    screen.mouse.setKey(Key::Space, true);
    screen.show();
    CHECK(textOf(scene, reload) == space);
    CHECK(textOf(scene, jump) == r);
    screen.mouse.setKey(Key::Space, false);
    screen.show();

    screen.click(screen.middleOf(jump));
    setHidden(scene, canvas, true);
    screen.show();
    setHidden(scene, canvas, false);
    screen.show();
    CHECK(textOf(scene, jump) == r);
}
