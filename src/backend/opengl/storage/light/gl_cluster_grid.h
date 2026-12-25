#pragma once

#include <cstdint>

#include "vkm_opengl/buffer/buffer.h"

#include "system/render/render_limits.h"

namespace Vkm::Engine {

/**
 * @brief The Forward+ cluster grid: per cluster, a bit for each light and each reflection probe of the frame that reaches it.
 *
 * GLClusterPass fills it on the GPU each frame.
 */
class GLClusterGrid {
    public:
        static constexpr uint32_t CLUSTER_X = 32;  ///< The grid's screen tiles across.
        static constexpr uint32_t CLUSTER_Y = 18;  ///< Its tiles down.
        static constexpr uint32_t CLUSTER_Z = 24;  ///< Its depth slices.

        static constexpr uint32_t NUM_CLUSTERS = CLUSTER_X * CLUSTER_Y * CLUSTER_Z;

        static constexpr uint32_t LIGHT_WORDS    = (Config::MAX_LIGHTS + 31) / 32;                               ///< The 32-bit words a cluster's lights take.
        static constexpr uint32_t CLUSTER_STRIDE = (LIGHT_WORDS + 1) * static_cast<uint32_t>(sizeof(uint32_t));  ///< A cluster's bytes, its lights' words and its probes' one: std430's Cluster.

        GLClusterGrid();
        ~GLClusterGrid();

        GLClusterGrid(const GLClusterGrid& other) = delete;
        GLClusterGrid& operator=(const GLClusterGrid& other) = delete;

        GLClusterGrid(GLClusterGrid && other) = delete;
        GLClusterGrid& operator=(GLClusterGrid && other) = delete;

    public:
        /// Binds the grid to the ClusterGrid SSBO binding point.
        void bind() const;

    private:
        Vkm::OpenGL::Buffer m_ssbo;  ///< Uninitialized: GLClusterPass writes every cluster before it is read.
};

} // namespace Vkm::Engine
