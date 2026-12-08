#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/// How the editor's fly camera moves, looks and zooms.
struct CameraSettings {
    float dollyStep       = 0.15f;
    float lookSensitivity = 0.002f;
    float moveSpeed       = 10.0f;
    float speedBoost      = 3.0f;

    float minPitch = -90.0f;
    float maxPitch = 90.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::CameraSettings)
    VKM_F(moveSpeed, 0.1f, 200.0f, "Meters a second the view flies")
    VKM_F(speedBoost, 1.0f, 20.0f, "How much faster it flies while Boost is held")
    VKM_F(lookSensitivity, 0.0001f, 0.01f, "How far the view turns for the mouse's move")
    VKM_F(dollyStep, 0.01f, 0.5f, "Share of the distance to the focus a wheel notch dollies, or zooms")
    VKM_F(minPitch, -90.0f, 0.0f, "How far below the horizon the view may look, in degrees")
    VKM_F(maxPitch, 0.0f, 90.0f, "How far above the horizon the view may look, in degrees")
VKM_REFLECT_END()
