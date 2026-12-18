#include "frame/draw/gl_occlusion_cull.h"

#include <algorithm>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "gl_profiler.h"
#include "storage/gl_target.h"
#include "convention/gl_bindings.h"
#include "frame/draw/gl_instance_batcher.h"
#include "core/frame/render_objects.h"

namespace Vkm::Engine {

using Vkm::OpenGL::DrawElementsIndirectCommand;

namespace {

namespace ComputeGroups = GLBindings::ComputeGroups;

constexpr int SET_COUNT = static_cast<int>(GLOcclusionCull::Set::Count);

void cullBarrier() {
    constexpr GLbitfield READERS = GL_COMMAND_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT
        | GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT;
    Vkm::OpenGL::memoryBarrier(READERS);
}

enum class Contents {
    Undefined,
    Zeroed
};

void ensureBytes(Vkm::OpenGL::Buffer& buffer, uint32_t bytes, Contents contents, const char* label) {
    if (bytes <= buffer.size()) return;
    buffer = Vkm::OpenGL::Buffer(label, Vkm::OpenGL::grownTo(bytes));
    if (contents == Contents::Zeroed) buffer.clear(GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, nullptr);
}

} // namespace

GLOcclusionCull::GLOcclusionCull()
    : m_pyramidProgram("scene/occlusion_cull/pyramid")
    , m_cullProgram("scene/occlusion_cull/instances") {}

GLOcclusionCull::~GLOcclusionCull() = default;

bool GLOcclusionCull::prepare(const GLInstanceBatcher& batch, const RenderObjects& objects) {
    const GLDrawList& list = batch.list();
    const std::vector<uint32_t>& instances = list.instances();
    const std::vector<DrawElementsIndirectCommand>& commands = list.commands();
    m_instanceCount = static_cast<uint32_t>(instances.size());
    m_commandCount  = static_cast<uint32_t>(commands.size());
    m_source        = list.instanceSpan();
    if (m_instanceCount == 0 || m_commandCount == 0 || !m_source) return false;

    // Each set starts as the batch's commands with no instances.
    m_commands.resize(static_cast<size_t>(m_commandCount) * SET_COUNT);
    for (int set = 0; set < SET_COUNT; ++set) {
        std::copy(commands.begin(), commands.end(), m_commands.begin() + set * m_commandCount);
    }
    for (DrawElementsIndirectCommand& command : m_commands) command.instanceCount = 0;

    // Counted into by the GPU, so not streamed.
    const auto commandBytes = static_cast<uint32_t>(m_commands.size() * sizeof(DrawElementsIndirectCommand));
    ensureBytes(m_commandBuffer, commandBytes, Contents::Undefined, "cull_commands");
    m_commandBuffer.update(m_commands.data(), commandBytes, 0);

    // Written by the cull alone.
    const auto instanceBytes = static_cast<uint32_t>(m_instanceCount * SET_COUNT * sizeof(uint32_t));
    ensureBytes(m_instanceBuffer, instanceBytes, Contents::Undefined, "cull_instances");

    // A grown buffer starts every object unseen, for the second draw. The cull reads the last verdicts from a copy: a hand-over draws an object twice, and the second instance must not read what the first just wrote.
    const auto visibleBytes = static_cast<uint32_t>(objects.models.size() * sizeof(uint32_t));
    ensureBytes(m_visibleBuffer, visibleBytes, Contents::Zeroed, "cull_visible");
    ensureBytes(m_lastBuffer, visibleBytes, Contents::Undefined, "cull_last");
    m_lastBuffer.copyFrom(m_visibleBuffer.span(0, visibleBytes));
    return true;
}

void GLOcclusionCull::bindBuffers() {
    namespace SSBO = GLBindings::SSBOBindingPoints;
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::CULL_SOURCE, m_source);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::CULL_VISIBLE, m_visibleBuffer.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::CULL_LAST, m_lastBuffer.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::CULL_COMMANDS, m_commandBuffer.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::CULL_INSTANCES, m_instanceBuffer.span());
    m_cullProgram.setUniform1i("u_instanceCount", static_cast<int>(m_instanceCount));
    m_cullProgram.setUniform1i("u_commandCount", static_cast<int>(m_commandCount));
}

void GLOcclusionCull::cullSeen() {
    PROFILE_GPU_SCOPE("Occlusion/Seen");
    bindBuffers();
    m_cullProgram.setUniform1i("u_againstDepth", 0);
    m_cullProgram.dispatch(ComputeGroups::covering(m_instanceCount, ComputeGroups::CULL));
    cullBarrier();
}

void GLOcclusionCull::ensurePyramid(uint32_t width, uint32_t height) {
    const uint32_t w = std::max((width + 1) / 2, 1u);
    const uint32_t h = std::max((height + 1) / 2, 1u);
    if (m_pyramid && m_pyramid->width() == w && m_pyramid->height() == h) return;

    // The whole chain, which the pyramid pass fills.
    Vkm::OpenGL::Sampling nearest;
    nearest.minFilter = GL_NEAREST_MIPMAP_NEAREST;
    nearest.magFilter = GL_NEAREST;

    const Vkm::OpenGL::TextureShape shape = {GL_TEXTURE_2D, GL_R32F, w, h, 1, Vkm::OpenGL::mipCount(w, h)};
    m_pyramid = std::make_unique<Vkm::OpenGL::Texture>("cull_pyramid", shape, nearest);
}

void GLOcclusionCull::cullAgainst(const GLTarget& scene, uint32_t width, uint32_t height) {
    ensurePyramid(width, height);
    buildPyramid(scene);

    PROFILE_GPU_SCOPE("Occlusion/Cull");
    bindBuffers();
    m_cullProgram.setUniform2f("u_sceneSize", static_cast<float>(width), static_cast<float>(height));
    m_cullProgram.setUniform1i("u_againstDepth", 1);
    m_cullProgram.dispatch(ComputeGroups::covering(m_instanceCount, ComputeGroups::CULL));
    cullBarrier();
}

void GLOcclusionCull::buildPyramid(const GLTarget& scene) {
    namespace Slots = GLBindings::CullTextureSlots;
    PROFILE_GPU_SCOPE("Occlusion/Pyramid");
    const uint32_t samples = scene.samples();
    scene.bindTexture(GLTarget::Attachment::Depth, samples > 1 ? Slots::DEPTH_MS : Slots::DEPTH);
    m_pyramid->bindSlot(Slots::PYRAMID);

    m_pyramidProgram.setUniform1i("u_samples", static_cast<int>(samples));

    uint32_t w = m_pyramid->width();
    uint32_t h = m_pyramid->height();
    for (int level = 0; w > 0 && h > 0; ++level) {
        m_pyramid->bindImage(0, GL_WRITE_ONLY, static_cast<uint32_t>(level));
        m_pyramidProgram.setUniform1i("u_level", level);
        m_pyramidProgram.dispatch(
            ComputeGroups::covering(w, ComputeGroups::IMAGE),
            ComputeGroups::covering(h, ComputeGroups::IMAGE)
        );
        // The next level reads this one.
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
        if (w == 1 && h == 1) break;
        w = std::max(w / 2, 1u);
        h = std::max(h / 2, 1u);
    }
}

void GLOcclusionCull::draw(const InstanceDraw& draw, Set set) const {
    // The set's own lists, end to end with the other sets' in the two buffers.
    const auto index = static_cast<uint32_t>(set);
    const uint32_t instanceBytes = m_instanceCount * uint32_t{sizeof(uint32_t)};
    const uint32_t commandBytes  = m_commandCount * uint32_t{sizeof(DrawElementsIndirectCommand)};
    const Vkm::OpenGL::BufferSpan instances{m_instanceBuffer.id(), index * instanceBytes, instanceBytes};
    const Vkm::OpenGL::BufferSpan commands{m_commandBuffer.id(), index * commandBytes, commandBytes};
    const GLenum front = turnForMirror(draw.mirrored);
    draw.mesh->pool().drawIndirect(draw.mesh->page(), instances, commands, draw.first, draw.count);
    Vkm::OpenGL::setFrontFace(front);
}

} // namespace Vkm::Engine
