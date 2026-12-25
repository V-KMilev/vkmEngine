#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"
#include "core/system.h"
#include "core/input_map.h"
#include "core/frame/host_view.h"
#include "view/camera_settings.h"
#include "view/editor_viewpoint.h"

namespace Vkm::Engine {

class Scene;
struct ViewAim;

/// The names of the actions that the fly camera reads.
namespace CameraActions {
    inline constexpr const char* MOVE_FORWARD = "Camera/Forward";  ///< Forward is positive, back is negative.
    inline constexpr const char* MOVE_RIGHT   = "Camera/Right";    ///< Right is positive, left is negative.
    inline constexpr const char* MOVE_UP      = "Camera/Up";       ///< Up is positive, down is negative.
    inline constexpr const char* BOOST        = "Camera/Boost";
    inline constexpr const char* LOOK         = "Camera/Look";     ///< While held, the pointer turns the view, and the wheel sets the fly speed.
    inline constexpr const char* ORBIT_KEY    = "Camera/OrbitKey"; ///< While held, ORBIT turns the view around the focus.
    inline constexpr const char* ORBIT        = "Camera/Orbit";
    inline constexpr const char* PAN          = "Camera/Pan";
} // namespace CameraActions

/**
 * @brief The editor's own view of the scene, and the fly controls that move it.
 *
 * The viewpoint is not an entity. The system runs in the Input stage, because later the view would be one frame behind the pointer.
 */
class CameraControllerSystem : public System {
    public:
        /// One control of the camera, as the help lists it.
        struct Control {
            std::string input;   ///< What to press or drag.
            std::string action;  ///< What it does.
        };

        /**
         * @brief What the view does in a frame.
         *
         * With Still, the frame is drawn from it, but it does not move. With Off, the viewport belongs to the game, and no view is published.
         */
        enum class Stance : uint8_t { Flies, Still, Off };

        CameraControllerSystem();
        ~CameraControllerSystem() override = default;

        CameraControllerSystem(const CameraControllerSystem& other) = delete;
        CameraControllerSystem& operator=(const CameraControllerSystem& other) = delete;

        CameraControllerSystem(CameraControllerSystem && other) = delete;
        CameraControllerSystem& operator=(CameraControllerSystem && other) = delete;

    public:
        /**
         * @brief Move the viewpoint by this frame's input, and publish the view.
         *
         * The input moves it only while the stance is Flies and the view does not look through a scene camera.
         *
         * @param ctx Gives the scene, the window and the clock, and receives hostView.
         */
        void update(FrameContext& ctx) override;

        /// The settings that the camera flies with.
        const CameraSettings& settings() const { return m_settings; }

        /**
         * @brief Set how the camera moves.
         *
         * @param settings Preferences::camera.
         */
        void setSettings(const CameraSettings& settings) { m_settings = settings; }

        /// The camera's controls, for the help to list.
        std::vector<Control> controls() const;

        /// Whether a look, an orbit or a pan is going on.
        bool isNavigating() const { return m_gesture != Gesture::None; }

        /// Whether an orbit is going on.
        bool isOrbiting() const { return m_gesture == Gesture::Orbit; }

        /// The factor on moveSpeed that the wheel has set.
        float speedScale() const { return m_speedScale; }

        /// How fast the view flies, in world units a second.
        float flySpeed() const { return m_settings.moveSpeed * m_speedScale; }

        /// For how many more seconds to show the fly speed.
        float speedShownFor() const { return m_speedShown; }

        /**
         * @brief Set what the view does.
         *
         * Except with Flies, the controller reads no input, and ignores focusOn() and viewAlongAxis().
         *
         * @param stance Still while a world opens, and Off while the game has the viewport.
         */
        void setStance(Stance stance) { m_stance = stance; }

        /// Whether the stance is Flies.
        bool isActive() const { return m_stance == Stance::Flies; }

        /**
         * @brief Set what the editor's panels are using, so that the fly camera does not react to it.
         *
         * @param pointer  Whether a panel is under the cursor or is being dragged.
         * @param keyboard Whether a panel is taking text input.
         */
        void setCapture(bool pointer, bool keyboard) {
            m_panelsOwnPointer  = pointer;
            m_panelsOwnKeyboard = keyboard;
        }

        /**
         * @brief Show the scene through one of its cameras, or go back to the viewpoint.
         *
         * The view goes back to the viewpoint when the entity no longer has a Camera and a Transform, and on focusOn() or viewAlongAxis().
         *
         * @param camera The camera to look through, or {} for the viewpoint.
         */
        void lookThrough(EntityId camera) { m_view.through = camera; }

        /// The camera that the view looks through, or {} for the viewpoint.
        EntityId lookingThrough() const { return m_view.through; }

        const EditorViewpoint& viewpoint() const { return m_viewpoint; }

        /// The vertical field of view, in radians.
        float fieldOfView() const { return m_view.camera.fovY; }

        /// Where the view looks in @p scene, from the viewpoint or from the camera that it looks through.
        ViewAim aim(const Scene& scene) const;

        /**
         * @brief Switch between perspective and orthographic.
         *
         * What is at the focus keeps its size on the screen.
         *
         * @param orthographic True for orthographic.
         */
        void setOrthographic(bool orthographic);

        /// Whether the view is orthographic.
        bool isOrthographic() const { return m_viewpoint.orthographic; }

        /**
         * @brief Set the viewpoint.
         *
         * @param viewpoint The new viewpoint.
         */
        void setViewpoint(const EditorViewpoint& viewpoint) { m_viewpoint = viewpoint; }

        /**
         * @brief Choose the viewpoint for a scene that has no saved one.
         *
         * It is the pose of the scene's active camera, or else a default place that looks at the origin.
         *
         * @param scene The scene that is being opened.
         */
        void startFrom(const Scene& scene);

        /**
         * @brief Look at @p target from @p distance away, in the direction that the view has.
         *
         * @param target    In world space.
         * @param distance  In world units. 0 for a target without a size: the view stays as far from it as it is, but no farther than it flies in a second.
         * @param clearance How far the scene reaches from @p target. An orthographic view stands behind all of it, and shows the target as large as from @p distance.
         */
        void focusOn(const glm::vec3& target, float distance, float clearance);

        /**
         * @brief Look at @p target along a world axis.
         *
         * The view is orthographic until it is turned.
         *
         * @param target    In world space.
         * @param direction From @p target to the viewpoint, along a world axis.
         * @param distance  The distance from which a perspective view would show the target as large, 0 for the focus distance as it is. A view that is already orthographic keeps its zoom.
         * @param clearance How far the scene reaches from @p target. The view stands behind all of it.
         */
        void viewAlongAxis(
            const glm::vec3& target,
            const glm::vec3& direction,
            float distance,
            float clearance
        );

    private:
        /**
         * @brief What the pointer does with the view.
         *
         * A gesture goes on until its own button is released.
         */
        enum class Gesture : uint8_t {
            None,
            Look,   ///< Right button: turn in place, and fly.
            Orbit,  ///< Alt and left button: turn around the focus.
            Pan,    ///< Middle button: slide sideways.
        };

        /// The gesture of this frame, from the buttons that are held.
        Gesture nextGesture() const;

        /**
         * @brief Apply this frame's input to the viewpoint: the gesture, the wheel and the fly keys.
         *
         * @param ctx Gives the window and the clock.
         */
        void fly(FrameContext& ctx);

        /**
         * @brief Move closer to the focus or away from it.
         *
         * An orthographic view is zoomed instead.
         *
         * @param notches Of the wheel. Each takes its share of the distance, so the focus is never passed, and as many back undo it.
         * @param forward The direction of the view.
         */
        void dolly(float notches, const glm::vec3& forward);

        /// The planes of the view: the default camera's, or farther apart where the focus needs it.
        void fitPlanes();

        /**
         * @brief Look at @p target from the focus distance, in the direction that the view has.
         *
         * @param target    In world space.
         * @param clearance How far the scene reaches from @p target. An orthographic view first moves the focus out until all of it is in front of the view.
         */
        void standBack(const glm::vec3& target, float clearance);

        /**
         * @brief Turn the view around the focus.
         *
         * @param turn How far the pointer moved, in pixels.
         */
        void orbit(const glm::vec2& turn);

        /**
         * @brief Slide the view sideways, so that the focus follows the pointer.
         *
         * @param drag       How far the pointer moved, in pixels.
         * @param viewPixels The height of the viewport, in pixels.
         */
        void pan(const glm::vec2& drag, float viewPixels);

        /// Turn the view by how far the pointer moved, within the limits for the pitch.
        void turn(const glm::vec2& turn);

        /// tan(fovY / 2): half the height that the view shows at a distance of one unit.
        float halfHeightPerUnit() const;

    private:
        InputMap        m_input;      ///< The fly camera's bindings, separate from the game's.
        HostView        m_view;       ///< The view that a frame publishes.
        EditorViewpoint m_viewpoint;

        CameraSettings m_settings;

        float m_speedScale = 1.0f;  ///< See speedScale().
        float m_speedShown = 0.0f;  ///< See speedShownFor().

        Gesture m_gesture           = Gesture::None;
        Stance  m_stance            = Stance::Flies;  ///< See setStance().
        bool    m_panelsOwnPointer  = false;          ///< See setCapture().
        bool    m_panelsOwnKeyboard = false;          ///< See setCapture().
};

} // namespace Vkm::Engine
