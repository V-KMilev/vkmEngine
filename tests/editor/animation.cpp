// The Animation panel as a person uses it, through ImGui without a window.

#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "panels/animation_panel.h"
#include "ui/style/editor_style.h"
#include "undo/command_stack.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("the Animation panel's lanes share the height its transport leaves, a row to two each, and its speed, loop and length are the card's") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, Animation{});
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    const float row = EditorStyle::px(EditorStyle::LIST_ROW);
    CHECK(AnimationPanel::laneHeight(0.0f) == row);
    CHECK(AnimationPanel::laneHeight(row * 5.0f) > row);
    CHECK(AnimationPanel::laneHeight(row * 5.0f) < row * 2.0f);
    CHECK(AnimationPanel::laneHeight(row * 100.0f) == row * 2.0f);

    // The card's Speed is not a row of the panel, so asking it to take the keyboard has no effect.
    ImGuiID speed = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("speed");
        speed = ImGui::GetID("##v");
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(speed);
    pointer.frame(draw);
    ImGuiID active = 0;
    pointer.frame([&] {
        draw();
        active = ImGui::GetActiveID();
    });
    CHECK(active != speed);
}

TEST("an Animation added from the Animation panel is the one Add Component adds") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // The button is the last thing drawn, over the disabled editor.
    glm::vec2 middle(0.0f);
    pointer.frame([&] {
        draw();
        const ImVec2 from = ImGui::GetItemRectMin();
        const ImVec2 to   = ImGui::GetItemRectMax();
        middle = {(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f};
    });
    pointer.moveTo(middle);
    pointer.frame(draw);
    for (const bool down : {true, false}) {
        pointer.button(down);
        pointer.frame(draw);
    }

    REQUIRE(scene.has<Animation>(id));
    CHECK(scene.get<Animation>(id).length == Animation{}.length);
}

TEST("the Animation panel's Stop is its card's: the clip stops at its start and poses the transform there, one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    Animation clip;
    clip.position.setKeyframe(0.0f, glm::vec3(1.0f, 2.0f, 3.0f));
    clip.position.setKeyframe(1.0f, glm::vec3(4.0f, 5.0f, 6.0f));
    clip.time    = 0.5f;
    clip.playing = true;
    scene.add(id, clip);
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // The Stop of clipTransport, under the panel's prefix.
    ImGuiID stop = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("an");
        stop = ImGui::GetID("###stop");
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(stop);
    pointer.frame(draw);

    const Animation& stopped = scene.get<Animation>(id);
    CHECK(!stopped.playing);
    CHECK(stopped.time == 0.0f);
    CHECK(scene.get<Transform>(id).position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(desk.state.document.commands.canUndo());
}

namespace {

// A hand on the Animation panel's timeline, over a clip with a position key at 0 s and one at `end`.
struct TimelineHand {
    TimelineHand(Desk& on, float end) : desk(on), entity(on.scene().createEntity()) {
        Animation keyed;
        keyed.position.setKeyframe(0.0f, glm::vec3(0.0f));
        keyed.position.setKeyframe(end, glm::vec3(4.0f, 0.0f, 0.0f));
        desk.scene().add(entity, Transform{});
        desk.scene().add(entity, keyed);
        desk.state.document.selection.select(entity);

        while (first < Pointer::WIDTH && !onDot(first)) {
            lane += STEP;
            if (lane < Pointer::HEIGHT) continue;
            lane = 0.0f;
            first += STEP;
        }
        while (last > first && !onDot(last)) last -= STEP;
    }

    void draw() {
        pointer.frame([&] { panel.draw(desk.ec); });
    }

    // The pointer's shape says that it can pull a dot.
    bool onDot(float x) {
        pointer.moveTo({x, lane});
        draw();
        return ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeEW;
    }

    void press(float x) {
        pointer.moveTo({x, lane});
        draw();
        pointer.button(true);
        draw();
        at = x;
    }

    // In small steps, as a hand does.
    void pullTo(float x) {
        const float from = at;
        for (int step = 1; step <= 20; ++step) {
            at = glm::mix(from, x, static_cast<float>(step) / 20.0f);
            pointer.moveTo({at, lane});
            draw();
        }
    }

    void release() {
        pointer.button(false);
        draw();
    }

    const Animation& clip() const { return desk.scene().get<Animation>(entity); }
    float length() const { return Animation::computeDuration(clip()); }

    static constexpr float STEP = 6.0f;  // Less than a dot is wide.

    Desk&          desk;
    EntityId       entity;
    Pointer        pointer;
    AnimationPanel panel;

    // Where the hand finds the dots, in pixels.
    float first = 0.0f;
    float last  = Pointer::WIDTH;
    float lane  = 0.0f;
    float at    = 0.0f;
};

} // namespace

TEST("a key's dot on the timeline follows the pointer, the last one past the end of the animation too, as one undo step") {
    Bench bench;
    openProject();
    TimelineHand hand(bench.desk, 2.0f);
    const float half = (hand.last - hand.first) * 0.5f;

    hand.press(hand.last);
    hand.pullTo(hand.last - half);
    CHECK_NEAR(hand.length(), 1.0f, 0.05f);
    hand.pullTo(hand.last + half);
    CHECK_NEAR(hand.length(), 3.0f, 0.05f);
    hand.pullTo(hand.last);
    CHECK(hand.length() == 2.0f);

    hand.pullTo(hand.last + half);
    hand.release();
    CommandStack& history = bench.desk.state.document.commands;
    history.undo(bench.desk.scene(), bench.desk.state);
    CHECK(hand.length() == 2.0f);
    CHECK(!history.canUndo());
}

TEST("the playhead pulled past the end of the animation stands on the end exactly, where Set Key replaces the last key") {
    Bench bench;
    openProject();
    TimelineHand hand(bench.desk, 2.0f);
    const float half = (hand.last - hand.first) * 0.5f;

    // Between the dots, so the press takes the playhead.
    hand.press(hand.last - half);
    CHECK_NEAR(hand.clip().time, 1.0f, 0.05f);
    hand.pullTo(hand.last + half);
    hand.release();
    CHECK(hand.clip().time == 2.0f);

    ImGuiID setKey = 0;
    hand.pointer.frame([&] {
        hand.panel.draw(hand.desk.ec);
        setKey = ImGui::GetID("###ankey");
    });
    ImGui::ActivateItemByID(setKey);
    hand.draw();
    CHECK(hand.clip().rotation.keyframes.size() == 1);
    CHECK(hand.clip().position.keyframes.size() == 2);
}

TEST("the timeline of a very short animation shows a second, so its last key can be pulled out that far") {
    Bench bench;
    openProject();
    TimelineHand hand(bench.desk, 0.1f);

    hand.press(hand.last);
    hand.pullTo(Pointer::WIDTH);
    CHECK(hand.length() > 0.9f);
}
