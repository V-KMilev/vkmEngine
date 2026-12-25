// The math a game builds on.

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include <glm/gtc/constants.hpp>

#include "base/math/aabb.h"
#include "base/math/axes.h"
#include "base/math/curve.h"
#include "base/math/frustum.h"
#include "base/math/random.h"
#include "base/math/ray.h"
#include "base/math/rotation.h"
#include "ecs/component/render/camera.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Math = Vkm::Engine::Math;

namespace {

glm::vec3 onScreen(const CameraView& eye, const glm::vec3& point) {
    const glm::vec4 clip = eye.projection * eye.view * glm::vec4(point, 1.0f);
    return {clip.x / clip.w, clip.y / clip.w, clip.w};
}

} // namespace

TEST("forward is -Z, right is +X and up is +Y for every helper, and a camera looks down its forward") {
    const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
    CHECK_NEAR(Math::computeForward(identity), glm::vec3(0.0f, 0.0f, -1.0f), 1e-6f);
    CHECK_NEAR(Math::computeRight(identity), glm::vec3(1.0f, 0.0f, 0.0f), 1e-6f);
    CHECK_NEAR(Math::computeUp(identity), glm::vec3(0.0f, 1.0f, 0.0f), 1e-6f);
    CHECK_NEAR(Math::WORLD_FORWARD, glm::vec3(0.0f, 0.0f, -1.0f), 0.0f);
    CHECK_NEAR(Math::WORLD_RIGHT, glm::cross(Math::WORLD_FORWARD, Math::WORLD_UP), 0.0f);

    // A positive yaw turns left, and a positive pitch looks up.
    const glm::quat left = Math::fromYawPitch(glm::half_pi<float>(), 0.0f);
    CHECK_NEAR(Math::computeForward(left), glm::vec3(-1.0f, 0.0f, 0.0f), 1e-6f);
    const glm::quat up = Math::fromYawPitch(0.0f, 0.5f);
    CHECK(Math::computeForward(up).y > 0.4f);
    // Back to a few float steps of a right angle, to the poles, where any yaw faces the same way; the yaw's leverage grows toward them as 1 / cos(pitch).
    const float steps = 4.0f * std::numeric_limits<float>::epsilon() * glm::half_pi<float>();
    for (const float yaw : {-2.5f, -0.3f, 0.0f, 1.1f, 3.0f}) {
        for (const float pitch : {-glm::half_pi<float>(), -1.2f, 0.0f, 0.7f, 1.5f, glm::half_pi<float>()}) {
            float readYaw = 0.0f, readPitch = 0.0f;
            Math::toYawPitch(Math::computeForward(Math::fromYawPitch(yaw, pitch)), readYaw, readPitch);
            CHECK_NEAR(readPitch, pitch, steps);
            if (std::abs(pitch) < glm::half_pi<float>()) CHECK_NEAR(readYaw, yaw, steps / std::cos(pitch));
        }
    }

    const glm::vec3 toward  = glm::normalize(glm::vec3(3.0f, 1.0f, -2.0f));
    const glm::quat looking = Math::lookRotation(toward);
    CHECK_NEAR(Math::computeForward(looking), toward, 1e-5f);
    CHECK_NEAR(Math::computeRight(looking).y, 0.0f, 1e-5f);

    const CameraView eye  = viewThrough(Camera{}, glm::vec3(1.0f, 2.0f, 3.0f), looking, 16.0f / 9.0f, std::nullopt);
    const glm::vec3 ahead = onScreen(eye, glm::vec3(1.0f, 2.0f, 3.0f) + 10.0f * toward);
    CHECK(ahead.z > 0.0f);
    CHECK_NEAR(glm::vec2(ahead), glm::vec2(0.0f), 1e-4f);
    const glm::vec3 aside = onScreen(
        eye,
        glm::vec3(1.0f, 2.0f, 3.0f) + 10.0f * toward + Math::computeRight(looking)
    );
    CHECK(aside.x > 0.05f);
}

TEST("the level direction of a vector does not depend on its length, and one straight up or down or of no length has none") {
    const glm::vec3 east(1.0f, 0.0f, 0.0f);
    const glm::vec3 none(0.0f);
    CHECK_NEAR(Math::leveled(glm::vec3(0.6f, 0.8f, 0.0f)), east, 1e-6f);
    CHECK_NEAR(Math::leveled(glm::vec3(3000.0f, 40.0f, 0.0f)), east, 1e-6f);
    CHECK_NEAR(Math::leveled(glm::vec3(4e-4f, 3e-4f, 0.0f)), east, 1e-6f);

    // The angle from straight up decides, so a long vector close to it has none either.
    CHECK(Math::leveled(glm::vec3(0.02f, 100.0f, 0.0f)) == none);
    CHECK(Math::leveled(glm::vec3(0.0f, -100.0f, 0.0f)) == none);
    CHECK(Math::leveled(none) == none);
    // Too short to divide by its length, as its square is no normal float.
    CHECK(Math::leveled(glm::vec3(3e-23f, 0.0f, 0.0f)) == none);
}

TEST("a seeded Rng repeats its stream, two seeds differ, and a draw stays in its range") {
    // The output of PCG32 for seed 42 and stream 54, from O'Neill's pcg32-demo.
    Math::Rng reference(42u, 54u);
    const uint32_t expected[] = {0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784bu, 0xcbed606eu};
    for (const uint32_t value : expected) CHECK(reference.nextU32() == value);

    Math::Rng a(1234u), b(1234u), c(1235u);
    int same = 0, differ = 0;
    for (int i = 0; i < 100; ++i) {
        const uint32_t x = a.nextU32();
        same   += x == b.nextU32();
        differ += x != c.nextU32();
    }
    CHECK(same == 100);
    CHECK(differ > 95);

    a.seed(1234u);
    Math::Rng fresh(1234u);
    const uint32_t again = a.nextU32();
    CHECK(again == fresh.nextU32());

    Math::Rng draws(7u);
    int outside  = 0;
    bool lowSeen = false, highSeen = false;
    for (int i = 0; i < 10000; ++i) {
        const float f = draws.nextFloat();
        const float g = draws.nextFloat(-2.0f, 3.0f);
        const int   n = draws.nextInt(-3, 4);
        outside  += f < 0.0f || f >= 1.0f || g < -2.0f || g >= 3.0f || n < -3 || n > 4;
        lowSeen  |= n == -3;
        highSeen |= n == 4;
    }
    CHECK(outside == 0);
    CHECK(lowSeen);
    CHECK(highSeen);
}

TEST("a whole number drawn over all of int, or a range wider than half of it, comes from all of that range") {
    const int least = std::numeric_limits<int>::min();
    const int most  = std::numeric_limits<int>::max();
    const int wide  = 2000000000;
    Math::Rng draws(7u);
    int below = 0, above = 0, outside = 0;
    for (int i = 0; i < 64; ++i) {
        const int all = draws.nextInt(least, most);
        below += all < 0;
        above += all > 0;
        const int span = draws.nextInt(-wide, wide);
        outside += span < -wide || span > wide;
    }
    CHECK(below > 0);
    CHECK(above > 0);
    CHECK(outside == 0);
    CHECK(draws.nextInt(most, most) == most);
    CHECK(draws.nextInt(least, least) == least);
}

TEST("a curve and a gradient run straight between their keys and hold past their ends") {
    Math::Curve none;
    CHECK(none.at(0.5f) == 1.0f);

    Math::Curve one;
    one.keys = {{0.3f, 4.0f}};
    CHECK(one.at(0.0f) == 4.0f);
    CHECK(one.at(1.0f) == 4.0f);

    // The keys are out of order on purpose.
    Math::Curve curve;
    curve.keys = {{0.6f, 3.0f}, {0.2f, 1.0f}};
    CHECK_NEAR(curve.at(0.0f), 1.0f, 1e-6f);
    CHECK_NEAR(curve.at(0.2f), 1.0f, 1e-6f);
    CHECK_NEAR(curve.at(0.4f), 2.0f, 1e-6f);
    CHECK_NEAR(curve.at(0.6f), 3.0f, 1e-6f);
    CHECK_NEAR(curve.at(1.0f), 3.0f, 1e-6f);

    Math::Gradient gradient;
    CHECK_NEAR(gradient.at(0.5f), glm::vec4(1.0f), 0.0f);
    gradient.keys = {{0.0f, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)}, {0.5f, glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)}};
    CHECK_NEAR(gradient.at(0.25f), glm::vec4(0.5f, 0.0f, 0.5f, 0.5f), 1e-6f);
    CHECK_NEAR(gradient.at(0.9f), glm::vec4(0.0f, 0.0f, 1.0f, 0.0f), 1e-6f);
}

TEST("a box is in a camera's view, out of it or across its edge as its corners say") {
    Camera lens;
    lens.zNear = 0.5f;
    lens.zFar  = 100.0f;
    const CameraView eye     = viewThrough(lens, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 1.0f, std::nullopt);
    const Math::Frustum view = Math::extractFrustum(eye.projection * eye.view);
    const auto box = [](const glm::vec3& center, float half) {
        return Math::AABB{center - glm::vec3(half), center + glm::vec3(half)};
    };

    CHECK(Math::frustumIntersectsAABB(view, box({0.0f, 0.0f, -10.0f}, 1.0f)));     // ahead
    CHECK(!Math::frustumIntersectsAABB(view, box({0.0f, 0.0f, 10.0f}, 1.0f)));     // behind
    CHECK(!Math::frustumIntersectsAABB(view, box({0.0f, 0.0f, -200.0f}, 1.0f)));   // past the far plane
    CHECK(!Math::frustumIntersectsAABB(view, box({0.0f, 0.0f, -0.1f}, 0.05f)));    // nearer than near
    CHECK(!Math::frustumIntersectsAABB(view, box({30.0f, 0.0f, -10.0f}, 1.0f)));   // to the right of the view
    CHECK(!Math::frustumIntersectsAABB(view, box({0.0f, -30.0f, -10.0f}, 1.0f)));  // below
    // The view's top and bottom edge at 10 m, at its default 70 degrees.
    const float edge = 10.0f * std::tan(lens.fovY * 0.5f);
    CHECK(Math::frustumIntersectsAABB(view, box({edge, 0.0f, -10.0f}, 0.5f)));
    CHECK(!Math::frustumIntersectsAABB(view, box({edge + 1.5f, 0.0f, -10.0f}, 0.5f)));
    CHECK(Math::frustumIntersectsAABB(view, box({-edge - 0.4f, 0.0f, -10.0f}, 0.5f)));
}

TEST("a ray meets a level plane ahead of it, and not one behind it or that it runs along") {
    const Math::Ray down{{1.0f, 5.0f, 2.0f}, glm::normalize(glm::vec3(1.0f, -1.0f, 0.0f))};
    const std::optional<glm::vec3> floor = Math::rayHitsLevel(down, 1.0f);
    REQUIRE(floor.has_value());
    CHECK_NEAR(*floor, glm::vec3(5.0f, 1.0f, 2.0f), 1e-5f);
    CHECK(!Math::rayHitsLevel(down, 6.0f));
    CHECK(!Math::rayHitsLevel(Math::Ray{{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}, 0.0f));
}

TEST("a box holds something whatever its size, and an empty or broken one holds nothing") {
    using Math::AABB;
    // A 50 micrometer mesh, a 10 km one, a flat floor and a line.
    CHECK(AABB{glm::vec3(0.0f), glm::vec3(5e-5f)}.valid());
    CHECK(AABB{glm::vec3(-5000.0f), glm::vec3(5000.0f)}.valid());
    CHECK(AABB{{-2.0f, 0.0f, -2.0f}, {2.0f, 0.0f, 2.0f}}.valid());
    CHECK(AABB{{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}.valid());
    // A point, the empty box, a box inside out on one axis, and bounds that are not numbers.
    CHECK(!AABB{glm::vec3(3.0f), glm::vec3(3.0f)}.valid());
    CHECK(!AABB::empty().valid());
    CHECK(!AABB{{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 1.0f}}.valid());
    CHECK(!AABB{glm::vec3(0.0f), glm::vec3(std::numeric_limits<float>::quiet_NaN())}.valid());
    CHECK(!AABB{glm::vec3(0.0f), glm::vec3(std::numeric_limits<float>::infinity())}.valid());
}

TEST("a point's distance to a box is 0 inside it, and to its nearest face, edge or corner outside") {
    const Math::AABB box{{-1.0f, 0.0f, -2.0f}, {3.0f, 4.0f, 2.0f}};
    CHECK(box.distanceTo({1.0f, 1.0f, 0.0f}) == 0.0f);
    CHECK(box.distanceTo(box.max) == 0.0f);
    CHECK(box.distanceTo({1.0f, 9.0f, 0.0f}) == 5.0f);
    // 3 past one face and 4 past another, then 2, 2 and 1 past three.
    CHECK(box.distanceTo({-4.0f, 8.0f, 0.0f}) == 5.0f);
    CHECK(box.distanceTo({5.0f, 6.0f, 3.0f}) == 3.0f);
}

TEST("a moved box holds every corner of the box it moved, and no more") {
    Math::Rng rng(99u);
    const Math::AABB local{{-1.0f, -0.5f, -2.0f}, {3.0f, 0.25f, 1.0f}};
    float worst = 0.0f;
    int unlike  = 0;
    for (int i = 0; i < 200; ++i) {
        // A statement for each draw, so every compiler makes them in the same order.
        const float ax = rng.nextFloat(-1, 1);
        const float ay = rng.nextFloat(-1, 1);
        const float az = rng.nextFloat(-1, 1);
        const glm::vec3 axis = glm::normalize(glm::vec3(ax, ay, az) + 0.01f);
        const float sx = rng.nextFloat(-3, 3);
        const float sy = rng.nextFloat(0.1f, 2);
        const float sz = rng.nextFloat(-1, 4);
        const glm::vec3 scale(sx, sy, sz);
        // Near the origin, and 10 km out, where a float's step is a millimeter.
        const float reach = i % 2 == 0 ? 50.0f : 10000.0f;
        const float ox    = rng.nextFloat(-reach, reach);
        const float oy    = rng.nextFloat(-reach, reach);
        const float oz    = rng.nextFloat(-reach, reach);
        const glm::vec3 offset(ox, oy, oz);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), offset);
        model = model * glm::mat4_cast(glm::angleAxis(rng.nextFloat(-6, 6), axis));
        model = glm::scale(model, scale);

        Math::AABB corners = Math::AABB::empty();
        for (int c = 0; c < 8; ++c) {
            const glm::vec3 corner(
                (c & 1) ? local.max.x : local.min.x,
                (c & 2) ? local.max.y : local.min.y,
                (c & 4) ? local.max.z : local.min.z
            );
            corners.expand(glm::vec3(model * glm::vec4(corner, 1.0f)));
        }
        const Math::AABB moved = Math::transform(model, local);
        const glm::vec3 apart  = glm::max(
            glm::abs(moved.min - corners.min),
            glm::abs(moved.max - corners.max)
        );
        const glm::vec3 largest = glm::max(glm::abs(moved.min), glm::abs(moved.max));
        const float step = std::numeric_limits<float>::epsilon() * std::max({largest.x, largest.y, largest.z});
        worst = std::max(worst, std::max({apart.x, apart.y, apart.z}) / step);

        // The same to the bit.
        const Math::AABB posed = Math::transform(glm::mat3(model), glm::vec3(model[3]), local);
        unlike += posed.min != moved.min || posed.max != moved.max;
    }
    // Either way of summing rounds six times, by half a float step of the largest coordinate at the most.
    CHECK(worst <= 6.0f);
    CHECK(unlike == 0);
}
