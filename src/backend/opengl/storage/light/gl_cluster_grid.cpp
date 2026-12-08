#include "storage/light/gl_cluster_grid.h"

#include "vkm_opengl/core/gl.h"

#include "convention/gl_bindings.h"
#include "storage/light/gl_probe_array.h"

namespace Vkm::Engine {

static_assert(GLProbeArray::MAX_PROBES <= 32, "a cluster has one word for the probes that reach it");

GLClusterGrid::GLClusterGrid() : m_ssbo("cluster_grid", NUM_CLUSTERS * CLUSTER_STRIDE) {}

GLClusterGrid::~GLClusterGrid() = default;

void GLClusterGrid::bind() const {
    Vkm::OpenGL::bindRange(
        GL_SHADER_STORAGE_BUFFER,
        GLBindings::SSBOBindingPoints::CLUSTER_GRID,
        m_ssbo.span()
    );
}

} // namespace Vkm::Engine
