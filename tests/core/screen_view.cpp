// The ray through a point of the window, and where a point of the world lands on a canvas.

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

#include <glm/gtx/norm.hpp>

#include "core/frame/screen_view.h"
#include "core/host_chrome.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/scene.h"

#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

float missOf(const Math::Ray& ray, const glm::vec3& point) {
    const glm::vec3 to = point - ray.origin;
    return glm::length(to - ray.direction * glm::dot(to, ray.direction));
}

// What rounding leaves at @p point: the point and the ray's start each half a float step on three axes, and the direction a few steps of the distance.
float roundingAt(const glm::vec3& point) {
    const glm::vec3 size = glm::abs(point);
    return 8.0f * FLT_EPSILON * std::max({size.x, size.y, size.z, 1.0f});
}

} // namespace

TEST("ScreenView gives the ray through a window point and where a world point lands on a canvas") {
    World frame;
    // 200 by 100, at 40 to the right and 20 down in the window.
    frame.chrome.viewport = {40, 20, 200, 100};
    CHECK(!ScreenView::of(frame).valid());

    // 10 m along +Z, looking at the origin.
    const EntityId eye = frame.scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 0.0f, 10.0f};
    frame.scene.add(eye, pose);
    frame.scene.add(eye, Camera{});
    const ScreenView view = ScreenView::of(frame);
    REQUIRE(view.valid());

    const auto middle = view.rayThrough({140.0f, 70.0f});
    REQUIRE(middle.has_value());
    CHECK_NEAR(middle->direction, glm::vec3(0.0f, 0.0f, -1.0f), 1e-4f);
    CHECK(view.rayThrough({140.0f, 30.0f})->direction.y > 0.1f);
    CHECK(view.rayThrough({220.0f, 70.0f})->direction.x > 0.1f);
    CHECK(!view.rayThrough({20.0f, 70.0f}).has_value());
    CHECK(!view.rayThrough({140.0f, 130.0f}).has_value());

    // Laid out 50 high, so a canvas pixel is two screen pixels.
    UICanvas canvas;
    canvas.referenceHeight = 50.0f;
    CHECK_NEAR(*view.toCanvas({0.0f, 0.0f, 0.0f}, canvas), glm::vec2(50.0f, 25.0f), 1e-3f);
    CHECK(view.toCanvas({0.0f, 1.0f, 0.0f}, canvas)->y < 24.0f);
    CHECK(view.toCanvas({1.0f, 0.0f, 0.0f}, canvas)->x > 51.0f);
    CHECK(!view.toCanvas({0.0f, 0.0f, 20.0f}, canvas).has_value());

    // The ray through the spot where a point lands passes through the point.
    const glm::vec3 lamp(2.0f, 1.5f, -3.0f);
    const glm::vec2 placed = *view.toCanvas(lamp, canvas) * 2.0f + glm::vec2(40.0f, 20.0f);
    const auto ray = view.rayThrough(placed);
    REQUIRE(ray.has_value());
    CHECK(missOf(*ray, lamp) <= roundingAt(lamp));
}

TEST("the ray through the spot where a point lands passes it within rounding, near the far plane and in a corner, 10 km from the world's origin as at it") {
    for (const float out : {0.0f, 10000.0f}) {
        World frame;
        frame.chrome.viewport = {40, 20, 200, 100};
        const EntityId eye = frame.scene.createEntity();
        Transform pose;
        pose.position = {out, 0.0f, 10.0f};
        frame.scene.add(eye, pose);
        frame.scene.add(eye, Camera{});
        const ScreenView view = ScreenView::of(frame);
        REQUIRE(view.valid());
        // A canvas pixel is a screen pixel.
        UICanvas canvas;
        canvas.referenceHeight = 100.0f;

        const Camera lens;
        const float up   = std::tan(lens.fovY / 2.0f);
        const float side = 2.0f * up;
        float worst = 0.0f;
        for (const float depth : {1.0f, 0.9f * lens.zFar}) {
            for (const glm::vec2 at : {glm::vec2(0.0f), glm::vec2(0.95f), glm::vec2(-0.95f, 0.95f)}) {
                const glm::vec3 point = pose.position + glm::vec3(at.x * side, at.y * up, -1.0f) * depth;
                const glm::vec2 spot = *view.toCanvas(point, canvas) + glm::vec2(40.0f, 20.0f);
                const auto ray = view.rayThrough(spot);
                REQUIRE(ray.has_value());
                worst = std::max(worst, missOf(*ray, point) / roundingAt(point));
            }
        }
        CHECK(worst <= 1.0f);
    }
}
