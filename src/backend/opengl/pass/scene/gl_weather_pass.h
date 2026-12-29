#pragma once

#include <memory>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"

#include "frame/water/gl_level_waters.h"
#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Draws what falls round the eye: raindrops with the crowns they throw up where they land, what drips off the roofs, and snowflakes.
 *
 * Nothing of it is kept. The place of each follows from its number and the time (shaders/opengl/scene/weather).
 */
class GLWeatherPass : public GLPass {
    public:
        /// What the program draws.
        enum class Kind { Drops, Splashes, Drips, Flakes };

        static constexpr float SPLASH_LIFE  = 0.11f;  ///< How long the crown of a drop that lands is seen, in seconds.
        static constexpr float SPLASH_BOX   = 20.0f;  ///< The edge of the square round the eye in which crowns are drawn each by itself, in meters.
        static constexpr float SWAY_SECONDS = 6.0f;   ///< The longest that a flake takes to sway to one side and back.

        static constexpr uint32_t SHELTER_RES   = 768;   ///< The edge of the map of what keeps off what falls, in texels.
        static constexpr float    SHELTER_TEXEL = 0.1f;  ///< Of it, in meters.

    public:
        GLWeatherPass();
        ~GLWeatherPass() override;

        GLWeatherPass(const GLWeatherPass& other) = delete;
        GLWeatherPass& operator=(const GLWeatherPass& other) = delete;

        GLWeatherPass(GLWeatherPass && other) = delete;
        GLWeatherPass& operator=(GLWeatherPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        struct Box;

        /// Where the map of what keeps it off lies.
        struct Shelter {
            glm::vec2 middle = glm::vec2(0.0f);  ///< Along X and Z.
            glm::vec2 toward = glm::vec2(0.0f);  ///< The way the wind blows, of length 1.
        };

    private:
        /// Work out what keeps off the rain and the snow, each into its layer of m_shelters, where the map of what lies open is drawn.
        Shelter findShelters(GLFrameContext& ctx);
        void findShelter(GLFrameContext& ctx, Kind kind, const Shelter& shelter);

        /**
         * @brief Draw a box of what falls, or of what it does on the ground.
         *
         * @param ctx  The frame.
         * @param kind What.
         * @param box  Which.
         * @param hard How much of the most there is, 0 to 1.
         */
        void draw(GLFrameContext& ctx, Kind kind, const Box& box, float hard);

    private:
        Vkm::OpenGL::Shader        m_shader;
        Vkm::OpenGL::ComputeShader m_shelter;

        std::unique_ptr<Vkm::OpenGL::Texture> m_shelters;  ///< A layer for the rain and one for the snow; held while something falls and what it left is wet.
        GLLevelWaters                         m_waters;    ///< Which drops splash on.
};

} // namespace Vkm::Engine
