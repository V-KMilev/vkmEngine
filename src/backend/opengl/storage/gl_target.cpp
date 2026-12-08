#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "storage/gl_target.h"

#include <algorithm>
#include <iterator>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"

namespace Vkm::Engine {

namespace {

struct AttachmentSpec {
    GLenum      point;
    GLenum      format;
    bool        linear;  ///< Linear rather than nearest sampling, single-sample only.
    const char* name;
};

namespace Out = GLBindings::FragmentOutputs;

constexpr AttachmentSpec SPECS[] = {
    {GL_COLOR_ATTACHMENT0 + Out::COLOR,          GL_RGBA16F,           true,  "target_color"},
    {GL_DEPTH_ATTACHMENT,                        GLDepth::EYE_FORMAT,  false, "target_depth"},
    {GL_COLOR_ATTACHMENT0 + Out::GBUFFER,        GL_RG16F,             false, "target_gbuffer"},
    {GL_COLOR_ATTACHMENT0 + Out::SKY_SHUT,       GL_R8,                false, "target_sky_shut"},
    {GL_COLOR_ATTACHMENT0 + Out::REFLECT_WEIGHT, GL_RGBA8,             false, "target_reflect_weight"},
    {GL_COLOR_ATTACHMENT0 + Out::REFLECT_ENV,    GL_R11F_G11F_B10F,    false, "target_reflect_env"},
};  ///< Indexed by GLTarget::Attachment. HDR color filters linearly; depth and the data images are read texel for texel. The color format is only the default.
static_assert(
    std::size(SPECS) == static_cast<size_t>(GLTarget::Attachment::Count),
    "Every GLTarget attachment needs a spec"
);

const AttachmentSpec& specOf(GLTarget::Attachment attachment) {
    return SPECS[static_cast<size_t>(attachment)];
}

GLenum pointOf(GLTarget::Attachment attachment) {
    return specOf(attachment).point;
}

} // namespace

GLTarget::GLTarget(Layout layout, GLenum colorFormat) : m_layout(layout), m_colorFormat(colorFormat) {}
GLTarget::~GLTarget() = default;

bool GLTarget::carries(Attachment attachment) const {
    switch (m_layout) {
        case Layout::Color:      return attachment == Attachment::Color;
        case Layout::Depth:      return attachment == Attachment::Depth;
        case Layout::ColorDepth: return attachment == Attachment::Color || attachment == Attachment::Depth;
        case Layout::Scene:
            return m_reflectInputs
                || (attachment != Attachment::ReflectWeight && attachment != Attachment::ReflectEnv);
    }
    return false;
}

void GLTarget::release() {
    // The FBO is kept for the next resize.
    const auto held = [](const Image& image) { return image.single.id() != 0 || image.multi.id() != 0; };
    if (std::none_of(m_images.begin(), m_images.end(), held)) return;

    for (size_t i = 0; i < ATTACHMENT_COUNT; ++i) detach(static_cast<Attachment>(i));
    m_width  = 0;
    m_height = 0;
}

void GLTarget::detach(Attachment attachment) {
    m_images[static_cast<size_t>(attachment)] = Image{};
}

void GLTarget::resize(uint32_t width, uint32_t height, uint32_t samples, bool reflectInputs) {
    const bool inputsChange = reflectInputs != m_reflectInputs;
    m_reflectInputs = reflectInputs;
    if (samples != m_requestedSamples) {
        m_requestedSamples = samples;

        // A multisample texture has its own caps per kind of format, below GL_MAX_SAMPLES on some drivers.
        const int32_t colorCap = Vkm::OpenGL::integer(GL_MAX_COLOR_TEXTURE_SAMPLES);
        const int32_t depthCap = Vkm::OpenGL::integer(GL_MAX_DEPTH_TEXTURE_SAMPLES);
        const uint32_t cap     = static_cast<uint32_t>(std::max(std::min(colorCap, depthCap), 1));

        const uint32_t clamped = std::clamp(samples, 1u, cap);
        if (clamped != m_samples) {
            m_samples = clamped;
            m_width   = 0;  // force a rebuild below, even at unchanged dimensions
        }
    }
    const bool rebuild = width != m_width || height != m_height;
    resize(width, height);
    if (!inputsChange || rebuild || m_width == 0) return;

    // The two images alone gained or dropped: the rest are as they were.
    for (const Attachment input : {Attachment::ReflectWeight, Attachment::ReflectEnv}) {
        detach(input);
        if (carries(input)) allocate(input);
    }
    if (!m_fbo.isComplete()) {
        LOG_ERROR("GLTarget framebuffer incomplete (%ux%u, %u samples)", width, height, m_samples);
    }
}

void GLTarget::resize(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return;
    if (width == m_width && height == m_height) return;
    m_width  = width;
    m_height = height;

    for (size_t i = 0; i < ATTACHMENT_COUNT; ++i) {
        const Attachment attachment = static_cast<Attachment>(i);
        detach(attachment);
        if (carries(attachment)) allocate(attachment);
    }

    if (!m_fbo.isComplete()) {
        LOG_ERROR("GLTarget framebuffer incomplete (%ux%u, %u samples)", width, height, m_samples);
    }
}

void GLTarget::allocate(Attachment attachment) {
    AttachmentSpec spec = specOf(attachment);
    if (attachment == Attachment::Color) spec.format = m_colorFormat;

    // Multisampled, it is read a sample at a time, so the resolve weighs each rather than a blit averaging them.
    Image& image = m_images[static_cast<size_t>(attachment)];
    const GLenum point = pointOf(attachment);
    if (m_samples > 1) {
        image.multi = Vkm::OpenGL::MultisampleTexture(spec.name, spec.format, m_width, m_height, m_samples);
        m_fbo.attach(point, image.multi);
        if (attachment == Attachment::Color) m_colorFbo.attach(point, image.multi);
        return;
    }
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = spec.linear ? GL_LINEAR : GL_NEAREST;
    sampling.magFilter = spec.linear ? GL_LINEAR : GL_NEAREST;
    image.single = Vkm::OpenGL::Texture(spec.name, {GL_TEXTURE_2D, spec.format, m_width, m_height}, sampling);
    m_fbo.attach(point, image.single);
    if (attachment == Attachment::Color) m_colorFbo.attach(point, image.single);
}

void GLTarget::bind() {
    const GLenum buffers[1] = { pointOf(Attachment::Color) };
    bindDrawing(buffers, 1);
}

void GLTarget::bindGBufferPass() {
    const GLenum buffers[2] = { GL_NONE, pointOf(Attachment::GBuffer) };
    bindDrawing(buffers, 2);
}

void GLTarget::bindForwardPass() {
    if (hasReflectInputs()) {
        // Indexed by fragment output location, the G-buffer's left untouched.
        const GLenum buffers[4] = {
            pointOf(Attachment::Color),
            GL_NONE,
            pointOf(Attachment::ReflectWeight),
            pointOf(Attachment::ReflectEnv)
        };
        bindDrawing(buffers, 4);
    } else {
        bind();
    }
}

void GLTarget::clearForFrame() {
    uint32_t drawn = 1;
    if (hasReflectInputs()) {
        // The reflection inputs too: a pixel nothing lit - the sky - has to read as reflecting nothing.
        const GLenum buffers[5] = {
            pointOf(Attachment::Color),
            pointOf(Attachment::GBuffer),
            pointOf(Attachment::SkyShut),
            pointOf(Attachment::ReflectWeight),
            pointOf(Attachment::ReflectEnv)
        };
        bindDrawing(buffers, 5);
        drawn = 5;
    } else if (m_layout == Layout::Scene) {
        const GLenum buffers[3] = {
            pointOf(Attachment::Color),
            pointOf(Attachment::GBuffer),
            pointOf(Attachment::SkyShut)
        };
        bindDrawing(buffers, 3);
        drawn = 3;
    } else {
        bind();
    }
    // Zero: a background G-buffer pixel reads to the reflections as no surface.
    for (uint32_t buffer = 0; buffer < drawn; ++buffer) m_fbo.clearColor(buffer, glm::vec4(0.0f));
    clearDepth();
}

void GLTarget::bindSurfacePass() {
    // Indexed by fragment output location, the G-buffer's left untouched and the reflection inputs' none while not carried.
    const bool   inputs     = hasReflectInputs();
    const GLenum buffers[5] = {
        pointOf(Attachment::Color),
        GL_NONE,
        inputs ? pointOf(Attachment::ReflectWeight) : GL_NONE,
        inputs ? pointOf(Attachment::ReflectEnv) : GL_NONE,
        pointOf(Attachment::SkyShut)
    };
    bindDrawing(buffers, 5);
}

void GLTarget::clearDepth() {
    m_fbo.clearDepth(GLDepth::EYE_CLEAR);
}

void GLTarget::bindColorAlone() {
    m_colorFbo.bind();
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(m_width), static_cast<int32_t>(m_height));
}

void GLTarget::bindDrawing(const GLenum* buffers, uint32_t count) {
    bindDrawBuffers(buffers, count);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(m_width), static_cast<int32_t>(m_height));
}

void GLTarget::bindDrawBuffers(const GLenum* buffers, uint32_t count) {
    m_fbo.bind();
    m_fbo.setDrawBuffers(buffers, count);
}

void GLTarget::bindTexture(Attachment attachment, uint32_t slot) const {
    const Image& image = m_images[static_cast<size_t>(attachment)];
    if (image.multi.id() != 0)  image.multi.bindSlot(slot);
    if (image.single.id() != 0) image.single.bindSlot(slot);
}

void GLTarget::bindImage(Attachment attachment, uint32_t unit, GLenum access) const {
    const Vkm::OpenGL::Texture& texture = m_images[static_cast<size_t>(attachment)].single;
    if (texture.id() != 0) texture.bindImage(unit, access);
}

void GLTarget::blitColorFrom(const GLTarget& src, const PixelBox& box) {
    // Color 0 alone, so the blit never lands in the G-buffer.
    const GLenum buffers[1] = { pointOf(Attachment::Color) };
    bindDrawBuffers(buffers, 1);
    blitFrom(src, box, GL_COLOR_BUFFER_BIT);
}

void GLTarget::blitDepthFrom(const GLTarget& src, const PixelBox& box) {
    blitFrom(src, box, GL_DEPTH_BUFFER_BIT);
}

void GLTarget::blitFrom(const GLTarget& src, const PixelBox& box, GLbitfield mask) {
    Vkm::OpenGL::FrameBuffer::blit(
        src.m_fbo,
        m_fbo,
        box.low.x,
        box.low.y,
        box.high.x,
        box.high.y,
        box.low.x,
        box.low.y,
        box.high.x,
        box.high.y,
        mask,
        GL_NEAREST
    );
}

} // namespace Vkm::Engine
