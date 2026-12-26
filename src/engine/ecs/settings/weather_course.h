#pragma once

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

/**
 * @brief One change of the weather: what it was, what it becomes, and when that began.
 *
 * The weather at any moment follows from it and the world's clock alone (WeatherData::on). So a tick that runs again finds the same weather, and so does every computer with the same course.
 */
struct WeatherCourse {
    WeatherSettings from;
    WeatherSettings to;
    double          start  = 0.0;              ///< On the world's clock, in seconds.
    glm::dvec2      travel = glm::dvec2(0.0);  ///< How far the wind had carried the air at the start (Wind::travel).
    float           wet    = 0.0f;             ///< The ground at the start (Rain::Ground).
    float           pools  = 0.0f;             ///< Its puddles.
};

/**
 * @brief Scene::state: the course that the scene's weather is on.
 *
 * WeatherSystem keeps it where the world is decided, and a server sends it to its clients (SnapshotHeader::weather).
 */
struct WeatherForecast {
    std::optional<WeatherCourse> course;           ///< None before the scene's first moment.
    uint32_t                     changes = 0;      ///< Counts the courses that this end decided on, by which a server knows what a client has.
    bool                         atOnce  = false;  ///< Set it to have what Environment::weather asks for as if it had always been so, the ground too, as when a match begins or a saved game is loaded. WeatherSystem clears it, and a client's does nothing.
};

} // namespace Vkm::Engine
