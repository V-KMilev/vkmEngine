// A rebinding: the next press becomes the key of an action, as a controls screen asks.

#include <filesystem>

#include "core/host_chrome.h"
#include "core/input_map.h"
#include "vkm_platform/input/input_state.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

struct Keyboard {
    InputMap   map;
    InputState device;
    HostChrome chrome;

    Keyboard() {
        map.setActions({
            {"Move/Right", {InputBinding::key(Key::D), InputBinding::key(Key::A, -1.0f)}},
            {"Fire", {InputBinding::mouse(MouseButton::Left)}},
            {"Menu", {InputBinding::key(Key::Escape)}},
        });
    }

    // Press the key for one frame, then let it go for one.
    void tap(Key key) {
        device.setKey(key, true);
        frame();
        device.setKey(key, false);
        frame();
    }

    void frame() {
        map.update(device, chrome.capturePointer, chrome.captureKeyboard);
        device.endFrame();
    }
};

} // namespace

TEST("the next press rebinds the asked direction of an action, keeping the other, and no action reads that press") {
    Keyboard input;
    input.map.rebindOnNextPress("Move/Right", -1.0f);
    CHECK(input.map.rebinding("Move/Right", -1.0f));
    CHECK(!input.map.rebinding("Move/Right"));

    input.device.setKey(Key::J, true);
    input.frame();
    CHECK(!input.map.rebinding("Move/Right", -1.0f));
    CHECK(input.map.axis("Move/Right") == 0.0f);
    CHECK(input.map.keyName("Move/Right", -1.0f) == bindingName(InputBinding::key(Key::J)));
    CHECK(input.map.keyName("Move/Right") == bindingName(InputBinding::key(Key::D)));
    input.device.setKey(Key::J, false);
    input.frame();

    input.device.setKey(Key::J, true);
    input.frame();
    CHECK(input.map.axis("Move/Right") == -1.0f);
    input.device.setKey(Key::J, false);
    input.frame();

    // A mouse button binds too, and its press is no shot.
    input.map.rebindOnNextPress("Fire");
    input.device.setButton(MouseButton::Right, true);
    input.frame();
    CHECK(!input.map.held("Fire"));
    CHECK(input.map.keyName("Fire") == bindingName(InputBinding::mouse(MouseButton::Right)));
}

TEST("Escape gives a rebinding up, and an action it would have pressed never hears it") {
    Keyboard input;
    input.map.rebindOnNextPress("Fire");
    input.device.setKey(Key::Escape, true);
    input.frame();
    CHECK(!input.map.rebinding("Fire"));
    CHECK(!input.map.pressed("Menu"));
    CHECK(input.map.keyName("Fire") == bindingName(InputBinding::mouse(MouseButton::Left)));

    // An action the game never listed is refused when the press comes.
    input.device.setKey(Key::Escape, false);
    input.frame();
    input.map.rebindOnNextPress("Nothing");
    input.tap(Key::K);
    CHECK(countInLog("No action 'Nothing'") == 1);
}

TEST("a key another action holds changes places with the one it replaces, in each action that shares it, and their other bindings stay") {
    const std::filesystem::path file = scratch() / "controls.json";
    const auto name = [](Key key) { return bindingName(InputBinding::key(key)); };
    Keyboard input;
    input.map.persistBindingsIn(file);
    input.map.setActions({
        {"Jump", {InputBinding::key(Key::Space)}},
        {"Reload", {InputBinding::key(Key::R), InputBinding::mouse(MouseButton::Middle)}},
        {"Use", {InputBinding::key(Key::R)}},
        {"Move/Right", {InputBinding::key(Key::D), InputBinding::key(Key::A, -1.0f)}},
        {"Wave", {}},
        {"Fire", {InputBinding::mouse(MouseButton::Left)}},
    });
    const auto rebind = [&](const char* action, Key key, float scale = 1.0f) {
        input.map.rebindOnNextPress(action, scale);
        input.tap(key);
    };
    rebind("Jump", Key::R);
    CHECK(input.map.keyName("Jump") == name(Key::R));
    CHECK(input.map.keyName("Reload") == name(Key::Space));
    CHECK(input.map.keyName("Use") == name(Key::Space));
    REQUIRE(input.map.bindings("Reload").size() == 2);
    CHECK(input.map.bindings("Reload")[1].is(MouseButton::Middle));

    // Its own other side, and a key bound to itself again.
    rebind("Move/Right", Key::A);
    CHECK(input.map.keyName("Move/Right") == name(Key::A));
    CHECK(input.map.keyName("Move/Right", -1.0f) == name(Key::D));
    rebind("Reload", Key::Space);
    CHECK(input.map.keyName("Reload") == name(Key::Space));
    CHECK(input.map.keyName("Use") == name(Key::Space));

    // With no key to give, the other is left without one.
    rebind("Wave", Key::R);
    CHECK(input.map.keyName("Wave") == name(Key::R));
    CHECK(input.map.bindings("Jump").empty());

    // The UI's click shares its button with the shot, and keeps it.
    input.map.rebindOnNextPress("Use");
    input.device.setButton(MouseButton::Left, true);
    input.frame();
    CHECK(input.map.keyName("Fire") == name(Key::Space));
    REQUIRE(input.map.bindings(InputActions::UI_CLICK).size() == 1);
    CHECK(input.map.bindings(InputActions::UI_CLICK)[0].is(MouseButton::Left));

    // Both ends of each swap are kept.
    Keyboard next;
    next.map.persistBindingsIn(file);
    next.map.setActions({{"Jump", {InputBinding::key(Key::Space)}}, {"Use", {InputBinding::key(Key::R)}}});
    CHECK(next.map.bindings("Jump").empty());
    CHECK(next.map.keyName("Use") == bindingName(InputBinding::mouse(MouseButton::Left)));
}
