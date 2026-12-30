#include "frame/water/gl_level_waters.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_base.h"

#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame/render_objects.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float LEVEL    = 0.1f;    ///< A water whose surface rises no more than this is level, in meters.
constexpr float WHOLE_CM = 100.0f;  ///< Heights are taken in parts of this to a meter, so that waves which die down in the cold do not change them every frame.

} // namespace

bool GLLevelWaters::follow(const RenderView& view, float reach) {
    const RenderObjects& objects = *view.objects;
    const glm::vec3& eye = view.camera.position;
    const float rise = view.lists.waves.surface.maxDisplacement().y;
    std::swap(m_waters, m_last);
    m_waters.clear();
    if (!objects.waters.empty()) {
        for (const uint32_t object : objects.scene) {
            const uint16_t water = objects.draws[object].water;
            if (water == 0) continue;
            const Math::AABB& box = objects.bounds[object];
            if (std::max(box.min.x - eye.x, eye.x - box.max.x) > reach || std::max(box.min.z - eye.z, eye.z - box.max.z) > reach) continue;
            // The cull grew the box by its waves. What still has a height runs down a slope, and its box says nothing of its banks.
            const float waves = std::max(objects.waters[water - 1u].moves.waves, 0.0f) * rise;
            if (box.max.y - box.min.y - 2.0f * waves > LEVEL) continue;
            const float crest = std::ceil(WHOLE_CM * box.max.y) / WHOLE_CM;
            const float rest  = std::round(WHOLE_CM * (box.max.y - waves)) / WHOLE_CM;
            m_waters.push_back({glm::vec4(box.min.x, box.min.z, box.max.x, box.max.z), glm::vec4(crest, rest, 0.0f, 0.0f)});
        }
    }
    return m_waters != m_last;
}

void GLLevelWaters::tell(Vkm::OpenGL::ShaderBase& program, Vkm::OpenGL::StreamRing& stream) const {
    program.setUniform1i("u_waterCount", static_cast<int32_t>(m_waters.size()));
    if (m_waters.empty()) return;
    const auto bytes = static_cast<uint32_t>(m_waters.size() * sizeof(WaterGPU));
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::LEVEL_WATERS, stream.write(m_waters.data(), bytes));
}

} // namespace Vkm::Engine
