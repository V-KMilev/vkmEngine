#include "pass/post/gl_exposure_pass.h"

#include <algorithm>

#include "vkm_opengl/core/context.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "convention/gl_bindings.h"
#include "io/project/render_settings.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t HISTOGRAM_BYTES = Exposure::BINS * sizeof(uint32_t);

} // namespace

GLExposurePass::GLExposurePass()
    : m_histogram("post/exposure/histogram")
    , m_bins("exposure_bins", HISTOGRAM_BYTES) {
    for (Vkm::OpenGL::ReadbackBuffer& readback : m_readbacks) {
        readback = Vkm::OpenGL::ReadbackBuffer("exposure_read", HISTOGRAM_BYTES);
    }
}

GLExposurePass::~GLExposurePass() = default;

float GLExposurePass::stops(const RenderSettings& settings, float seconds) {
    if (!settings.autoExposure) dropPending();

    // Oldest first, so the last read is the newest; a copy still in flight holds the rest back.
    const uint32_t* newest = nullptr;
    for (uint32_t i = 0; i < READBACKS; ++i) {
        Vkm::OpenGL::ReadbackBuffer& readback = m_readbacks[(m_next + i) % READBACKS];
        if (!readback.pending()) continue;
        if (!readback.arrived()) break;
        newest = static_cast<const uint32_t*>(readback.data());
    }
    return m_adaptation.update(newest, seconds, settings);
}

void GLExposurePass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    if (!view.settings->autoExposure || !view.hasCamera || ctx.draw == GLFrameContext::Draw::Warming) return;
    measure(*ctx.scene, view.sceneWidth(), view.sceneHeight(), view.frameSeconds);
}

void GLExposurePass::measure(const GLTarget& scene, uint32_t width, uint32_t height, float seconds) {
    m_owed = std::min(m_owed + seconds * MEASURE_RATE, 1.0f);
    Vkm::OpenGL::ReadbackBuffer& readback = m_readbacks[m_next];
    if (m_owed < 1.0f || readback.pending()) return;
    m_owed = 0.0f;

    namespace Groups = GLBindings::ComputeGroups;
    namespace SSBO   = GLBindings::SSBOBindingPoints;
    m_bins.clear(GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::EXPOSURE_HISTOGRAM, m_bins.span());
    scene.bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::SCENE_COLOR);
    const auto stride = static_cast<uint32_t>(Exposure::STRIDE);
    m_histogram.dispatch(
        Groups::covering((width + stride - 1) / stride, Groups::IMAGE),
        Groups::covering((height + stride - 1) / stride, Groups::IMAGE)
    );

    Vkm::OpenGL::memoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    readback.capture(m_bins);
    m_next = (m_next + 1) % READBACKS;
}

void GLExposurePass::forget() {
    dropPending();
    m_adaptation.forget();
}

void GLExposurePass::dropPending() {
    for (Vkm::OpenGL::ReadbackBuffer& readback : m_readbacks) readback.drop();
}

} // namespace Vkm::Engine
