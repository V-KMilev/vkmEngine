#pragma once

#include <vector>

#include <glm/glm.hpp>

namespace Vkm::OpenGL {
    class ShaderBase;
    class StreamRing;
}

namespace Vkm::Engine {

struct RenderView;

/**
 * @brief The waters round the eye that lie level: no snow stays on them, and raindrops splash on them.
 */
class GLLevelWaters {
    public:
        GLLevelWaters() = default;
        ~GLLevelWaters() = default;

        GLLevelWaters(const GLLevelWaters& other) = default;
        GLLevelWaters& operator=(const GLLevelWaters& other) = default;

        GLLevelWaters(GLLevelWaters && other) = default;
        GLLevelWaters& operator=(GLLevelWaters && other) = default;

    public:
        /**
         * @brief Find them for this frame.
         *
         * @param view  Its objects, waves and camera.
         * @param reach How far from the eye a water may begin along X and Z, in meters.
         * @return Whether they are others than the last time, or stand at another height.
         */
        bool follow(const RenderView& view, float reach);

        /// Hand them to @p program, which takes shaders/opengl/scene/weather/level_waters.glsl, through the frame's @p stream.
        void tell(Vkm::OpenGL::ShaderBase& program, Vkm::OpenGL::StreamRing& stream) const;

    private:
        /// LevelWater in level_waters.glsl, in std430.
        struct WaterGPU {
            glm::vec4 area  = glm::vec4(0.0f);  ///< xy: its least X and Z, zw: its greatest.
            glm::vec4 level = glm::vec4(0.0f);  ///< x: how high its waves rise, y: how high it lies without them. zw: unused.

            bool operator==(const WaterGPU& other) const { return area == other.area && level == other.level; }
        };

    private:
        std::vector<WaterGPU> m_waters;
        std::vector<WaterGPU> m_last;  ///< Those of the last time.
};

} // namespace Vkm::Engine
