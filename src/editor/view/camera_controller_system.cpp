#define VKM_LOG_CATEGORY "EDITOR"

#include "view/camera_controller_system.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "vkm_log/logger.h"

#include "base/profiler.h"
#include "core/clock.h"
#include "core/host_chrome.h"
#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/render/camera.h"
#include "view/view_placement.h"

namespace Vkm::Engine {

namespace {

void installCameraBindings(InputMap& map) {
    using Platform::Key;
    using Platform::MouseButton;

    // Two keys share one axis, so that pressing both cancels out.
    const auto axis = [](const char* action, Key ahead, Key back) {
        return InputAction{action, { InputBinding::key(ahead), InputBinding::key(back, -1.0f) }};
    };
    // The mouse buttons are bound too, so that the same rules decide whether the panels own them.
    map.setActions({
        axis(CameraActions::MOVE_FORWARD, Key::W, Key::S),
        axis(CameraActions::MOVE_RIGHT,   Key::D, Key::A),
        axis(CameraActions::MOVE_UP,      Key::Q, Key::E),
        {CameraActions::BOOST,     { InputBinding::key(Key::LeftShift) }},
        {CameraActions::LOOK,      { InputBinding::mouse(MouseButton::Right) }},
        {CameraActions::ORBIT,     { InputBinding::mouse(MouseButton::Left) }},
        {CameraActions::PAN,       { InputBinding::mouse(MouseButton::Middle) }},
        {CameraActions::ORBIT_KEY, { InputBinding::key(Key::LeftAlt), InputBinding::key(Key::RightAlt) }},
    });
}

constexpr float SPEED_STEP          = 1.25f;  ///< The factor on the fly speed for each notch of the wheel.
constexpr float SPEED_RANGE         = 16.0f;  ///< The most that the wheel can multiply or divide moveSpeed by.
constexpr float SPEED_SHOWN_SECONDS = 1.5f;   ///< How long the fly speed is shown after the wheel changed it.

} // namespace

CameraControllerSystem::CameraControllerSystem() {
    installCameraBindings(m_input);
}

std::vector<CameraControllerSystem::Control> CameraControllerSystem::controls() const {
    using namespace CameraActions;
    // The name of the binding number `at` of an action. The first binding of an axis drives it up, and the second drives it down.
    const auto name = [&](const char* action, size_t at = 0) {
        const std::vector<InputBinding>& bound = m_input.bindings(action);
        return at < bound.size() ? bindingName(bound[at]) : std::string("(unbound)");
    };
    // Forward, left, back, right, up and down.
    const std::pair<const char*, size_t> keys[] = {
        {MOVE_FORWARD, 0}, {MOVE_RIGHT, 1}, {MOVE_FORWARD, 1}, {MOVE_RIGHT, 0}, {MOVE_UP, 0}, {MOVE_UP, 1},
    };
    std::string flies;
    for (const auto& [action, at] : keys) flies += name(action, at) + " ";
    const std::string look = name(LOOK) + " drag";
    return {
        {look,                                            "Look; " + flies + "fly, " + name(BOOST) + " faster"},
        {look + " + wheel",                               "Fly speed"},
        {name(ORBIT_KEY) + " + " + name(ORBIT) + " drag", "Orbit the focus"},
        {name(PAN) + " drag",                             "Pan"},
        {"Wheel",                                         "Dolly toward the focus"},
    };
}

void CameraControllerSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("CameraControllerSystem");

    m_speedShown = std::max(m_speedShown - ctx.clock.deltaTime(), 0.0f);

    if (m_stance != Stance::Flies) m_gesture = Gesture::None;
    if (m_stance == Stance::Off) return;

    const Scene& scene = ctx.scene;
    if (m_view.through && !(scene.has<Camera>(m_view.through) && scene.has<Transform>(m_view.through))) {
        m_view.through = {};
    }

    if (m_stance == Stance::Flies) {
        m_input.update(ctx.device, m_panelsOwnPointer, m_panelsOwnKeyboard);
        if (!m_view.through) fly(ctx);
        else                 m_gesture = Gesture::None;
    }

    m_view.position           = m_viewpoint.position;
    m_view.rotation           = Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
    m_view.camera.projection  = m_viewpoint.orthographic ? ProjectionType::Orthographic
                                                         : ProjectionType::Perspective;
    m_view.camera.orthoHeight = m_viewpoint.orthoHeight;
    fitPlanes();
    ctx.hostView = &m_view;
}

void CameraControllerSystem::fitPlanes() {
    const Camera made;
    m_view.camera.zNear = std::min(made.zNear, m_viewpoint.focus * EditorViewpoint::FRAMED_NEAREST);
    m_view.camera.zFar  = std::max(made.zFar, m_viewpoint.focus * EditorViewpoint::FRAMED_FARTHEST);
}

CameraControllerSystem::Gesture CameraControllerSystem::nextGesture() const {
    switch (m_gesture) {
        case Gesture::Look:
            if (m_input.held(CameraActions::LOOK)) return Gesture::Look;
            break;
        case Gesture::Orbit:
            if (m_input.held(CameraActions::ORBIT)) return Gesture::Orbit;
            break;
        case Gesture::Pan:
            if (m_input.held(CameraActions::PAN)) return Gesture::Pan;
            break;
        case Gesture::None:
            break;
    }
    if (m_input.held(CameraActions::LOOK)) return Gesture::Look;
    // Pressed now and not only held, so that a left drag that began as a pick does not become an orbit.
    const bool orbit = m_input.pressed(CameraActions::ORBIT) && m_input.held(CameraActions::ORBIT_KEY);
    if (orbit) return Gesture::Orbit;
    if (m_input.pressed(CameraActions::PAN)) return Gesture::Pan;
    return Gesture::None;
}

void CameraControllerSystem::fly(FrameContext& ctx) {
    const Gesture gesture = nextGesture();
    m_gesture = gesture;

    const glm::vec2 delta = m_input.pointerDelta();
    const float wheel     = m_input.uiWheel();
    const float height    = static_cast<float>(ctx.chrome.viewportIn(ctx.window.get()).height);

    const bool turning = gesture == Gesture::Look || gesture == Gesture::Orbit;
    if (m_viewpoint.untilTurned && turning && (delta.x != 0.0f || delta.y != 0.0f)) setOrthographic(false);

    if (gesture == Gesture::Orbit) orbit(delta);
    if (gesture == Gesture::Pan)   pan(delta, height);
    if (gesture == Gesture::Look)  turn(delta);

    const glm::quat rotation = Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
    const glm::vec3 forward  = Math::computeForward(rotation);
    const glm::vec3 right    = Math::computeRight(rotation);

    if (std::abs(wheel) > glm::epsilon<float>()) {
        if (gesture == Gesture::Look) {
            const float scaled = m_speedScale * std::pow(SPEED_STEP, wheel);
            m_speedScale = std::clamp(scaled, 1.0f / SPEED_RANGE, SPEED_RANGE);
            m_speedShown = SPEED_SHOWN_SECONDS;
        } else {
            dolly(wheel, forward);
        }
    }

    if (gesture != Gesture::Look) return;

    float speed = flySpeed() * ctx.clock.deltaTime();
    if (m_input.held(CameraActions::BOOST)) {
        speed *= m_settings.speedBoost;
    }

    glm::vec3& position = m_viewpoint.position;
    position += forward        * (m_input.axis(CameraActions::MOVE_FORWARD) * speed);
    position += right          * (m_input.axis(CameraActions::MOVE_RIGHT)   * speed);
    position += Math::WORLD_UP * (m_input.axis(CameraActions::MOVE_UP)      * speed);
}

void CameraControllerSystem::turn(const glm::vec2& turn) {
    m_viewpoint.yaw   -= turn.x * m_settings.lookSensitivity;
    m_viewpoint.pitch -= turn.y * m_settings.lookSensitivity;
    m_viewpoint.pitch = std::clamp(
        m_viewpoint.pitch,
        glm::radians(m_settings.minPitch),
        glm::radians(m_settings.maxPitch)
    );
}

void CameraControllerSystem::orbit(const glm::vec2& turn) {
    const glm::vec3 before = Math::computeForward(Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch));
    const glm::vec3 focus  = m_viewpoint.position + before * m_viewpoint.focus;
    this->turn(turn);
    const glm::vec3 after = Math::computeForward(Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch));
    m_viewpoint.position = focus - after * m_viewpoint.focus;
}

void CameraControllerSystem::pan(const glm::vec2& drag, float viewPixels) {
    // World units to one pixel at the focus.
    const float halfHeight = m_viewpoint.orthographic ? m_viewpoint.orthoHeight
                                                      : m_viewpoint.focus * halfHeightPerUnit();
    const float perPixel = 2.0f * halfHeight / std::max(viewPixels, 1.0f);

    const glm::quat rotation = Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
    m_viewpoint.position -= Math::computeRight(rotation) * (drag.x * perPixel);
    m_viewpoint.position += Math::computeUp(rotation)    * (drag.y * perPixel);
}

ViewAim CameraControllerSystem::aim(const Scene& scene) const {
    const Transform* lens = scene.tryGet<Transform>(m_view.through);
    const glm::vec3  from = lens ? resolvedWorldPosition(scene, m_view.through, *lens) : m_viewpoint.position;

    ViewAim aim;
    aim.rotation = lens ? resolvedWorldRotation(scene, m_view.through, *lens)
                        : Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
    aim.ray      = {from, Math::computeForward(aim.rotation)};
    aim.focus    = m_viewpoint.focus;
    aim.known    = true;
    return aim;
}

void CameraControllerSystem::startFrom(const Scene& scene) {
    m_viewpoint = {};
    // A new ActiveCamera, because no camera was chosen yet in the world that was just opened.
    const EntityId camera = ActiveCamera{}.of(scene);
    if (scene.has<Transform>(camera)) {
        // From the hierarchy, because no frame has made the camera's WorldTransform yet.
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, camera);
        m_viewpoint.position = glm::vec3(world[3]);
        Math::toYawPitch(
            Math::computeForward(Math::worldRotationOf(world)),
            m_viewpoint.yaw,
            m_viewpoint.pitch
        );
        return;
    }
    Math::toYawPitch(-m_viewpoint.position, m_viewpoint.yaw, m_viewpoint.pitch);
}

void CameraControllerSystem::dolly(float notches, const glm::vec3& forward) {
    float& reach     = m_viewpoint.orthographic ? m_viewpoint.orthoHeight : m_viewpoint.focus;
    const float from = reach;
    reach = std::max(from * std::pow(1.0f - m_settings.dollyStep, notches), glm::epsilon<float>());
    if (!m_viewpoint.orthographic) m_viewpoint.position += forward * (from - reach);
}

float CameraControllerSystem::halfHeightPerUnit() const {
    return std::tan(m_view.camera.fovY * 0.5f);
}

void CameraControllerSystem::setOrthographic(bool orthographic) {
    m_viewpoint.untilTurned = false;
    if (orthographic == m_viewpoint.orthographic) return;

    if (orthographic) {
        m_viewpoint.orthoHeight = m_viewpoint.focus * halfHeightPerUnit();
    } else {
        // To the distance at which a perspective view shows the focus at the same height.
        const glm::quat rotation = Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
        const glm::vec3 forward  = Math::computeForward(rotation);
        const glm::vec3 focus    = m_viewpoint.position + forward * m_viewpoint.focus;
        m_viewpoint.focus        = m_viewpoint.orthoHeight / halfHeightPerUnit();
        m_viewpoint.position     = focus - forward * m_viewpoint.focus;
    }
    m_viewpoint.orthographic = orthographic;
}

void CameraControllerSystem::standBack(const glm::vec3& target, float clearance) {
    // In an orthographic view, standing further back changes only what the near plane cuts off.
    if (m_viewpoint.orthographic) {
        m_viewpoint.focus = std::max(m_viewpoint.focus, clearance + Camera{}.zNear);
    }
    const glm::quat rotation = Math::fromYawPitch(m_viewpoint.yaw, m_viewpoint.pitch);
    m_viewpoint.position = target - Math::computeForward(rotation) * m_viewpoint.focus;
}

void CameraControllerSystem::focusOn(const glm::vec3& target, float distance, float clearance) {
    if (!isActive()) return;

    if (distance <= 0.0f) {
        // An orthographic view is as near as it is zoomed in, however far back it stands.
        const float away = m_viewpoint.orthographic
            ? m_viewpoint.orthoHeight / halfHeightPerUnit()
            : glm::length(m_viewpoint.position - target);
        distance = away < glm::epsilon<float>() ? flySpeed() : std::min(away, flySpeed());
    }

    m_view.through    = {};
    m_viewpoint.focus = distance;
    if (m_viewpoint.orthographic) m_viewpoint.orthoHeight = distance * halfHeightPerUnit();
    standBack(target, clearance);
    LOG_DEBUG("FocusOn target=(%.2f,%.2f,%.2f) distance=%.2f", target.x, target.y, target.z, distance);
}

void CameraControllerSystem::viewAlongAxis(
    const glm::vec3& target,
    const glm::vec3& direction,
    float distance,
    float clearance
) {
    if (!isActive()) return;

    const float length = glm::length(direction);
    if (length < glm::epsilon<float>()) return;
    const glm::vec3 along = direction / length;

    m_view.through = {};
    Math::toYawPitch(-along, m_viewpoint.yaw, m_viewpoint.pitch);
    // Straight up and down have no heading, so +X is at the right, as in the default view.
    if (along.y != 0.0f) m_viewpoint.yaw = 0.0f;
    if (distance > 0.0f) m_viewpoint.focus = distance;
    if (!m_viewpoint.orthographic) {
        setOrthographic(true);
        m_viewpoint.untilTurned = true;
    }

    standBack(target, clearance);
}

} // namespace Vkm::Engine
