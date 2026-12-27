#pragma once

#include <string>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/// The sky, and the light that the scene gets from it.
struct SkySettings {
    std::string hdrPath;
    float       intensity  = 1.0f;
    bool        showSkybox = true;

    // A simulated atmosphere in place of hdrPath.
    bool  procedural       = true;
    float mie              = 5.0f;
    float sunDiscIntensity = 5.0f;

    float sunElevation = 50.0f;
    float sunAzimuth   = 30.0f;

    // The sun's light. With the procedural sky it replaces the color and the intensity of the key Light.
    glm::vec3 lightColor     = {1.0f, 0.96f, 0.90f};
    float     lightIntensity = 3.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::SkySettings)
    VKM_F(hdrPath, "The sky's image, an .hdr of the project's")
    VKM_F(intensity, 0.0f, 10.0f, "How bright the sky is, and the light that comes from it")
    VKM_F(showSkybox, "Off hides the sky's picture; it still lights the scene")
    VKM_F(procedural, "Bakes an atmosphere instead of the HDR, and drives the key light")
    VKM_F(mie, 0.0f, 10.0f, "Haze: the white round the sun; 1 is pristine air")
    VKM_F(sunDiscIntensity, 0.0f, 20.0f, "The drawn sun per unit of its light")
    VKM_F(sunElevation, -90.0f, 90.0f, "Degrees above the horizon; below zero is night")
    VKM_F(sunAzimuth, -180.0f, 180.0f, "Degrees around the horizon, from +Z toward +X")
    VKM_F(lightColor, "The key light's color with the sun overhead")
    VKM_F(lightIntensity, 0.0f, 20.0f, "The sun's light overhead; the sky follows it")
VKM_REFLECT_END()
