#include "pass/scene/gl_particle_pass.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "asset/gl_asset_mirror.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "gl_screen_triangle.h"
#include "storage/light/gl_shadow_atlas.h"
#include "storage/light/gl_cluster_grid.h"
#include "base/math/aabb.h"
#include "base/profiler.h"
#include "ecs/component/effect/particle_emitter.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

float screensCovered(const RenderView& view, const std::vector<ParticleData>& alpha) {
    const CameraData& eye = view.camera;
    const float xScale = eye.projection[0][0];
    const float yScale = eye.projection[1][1];
    const float xReach = std::sqrt(1.0f + xScale * xScale);
    const float yReach = std::sqrt(1.0f + yScale * yScale);
    const float pixels = yScale * static_cast<float>(view.sceneHeight());
    float covered = 0.0f;
    for (const ParticleData& p : alpha) {
        const glm::vec3 at = glm::vec3(eye.view * glm::vec4(glm::vec3(p.positionSize), 1.0f));
        const float radius = p.positionSize.w;
        const float depth  = -at.z;
        const bool shown   = depth + radius > eye.zNear
            && std::abs(at.x) * xScale - depth <= radius * xReach
            && std::abs(at.y) * yScale - depth <= radius * yReach;
        if (!shown) continue;
        const float side = radius * pixels / std::max(depth, radius);
        covered += side * side;
    }
    return covered / static_cast<float>(std::max(view.sceneWidth() * view.sceneHeight(), 1u));
}

bool boundEyeDrawn(Math::AABB& box, const std::vector<ParticleData>& particles) {
    bool layered = false;
    for (const ParticleData& p : particles) {
        layered = layered || p.params.w > 0.5f;
        if (p.params.w <= 0.5f) box.expand(ParticleData::boundsOf(p));
    }
    return layered;
}

bool boundEyeDrawn(
    Math::AABB& box,
    const std::vector<ParticleStrip>& strips,
    const std::vector<StripPoint>& points
) {
    bool layered = false;
    for (const ParticleStrip& strip : strips) {
        for (uint32_t i = strip.first; i < strip.first + strip.count; ++i) {
            layered = layered || points[i].look.z > 0.5f;
            if (points[i].look.z <= 0.5f) box.expand(StripPoint::boundsOf(points[i]));
        }
    }
    return layered;
}

float bendDistance(const RenderView::SceneLists& lists) {
    const ParticleLists& bends = lists.particlesOf(ParticleBlend::Distortion);
    float most = 0.0f;
    for (const ParticleData& p : bends.billboards) most = std::max(most, std::abs(p.trail.w));
    for (const ParticleStrip& strip : bends.strips) {
        for (uint32_t i = strip.first; i < strip.first + strip.count; ++i) {
            most = std::max(most, std::abs(lists.stripPoints[i].look.y));
        }
    }
    return GLParticlePass::BEND_REACH * most;
}

GLTarget::PixelBox pixelsOf(const Math::AABB& box, const CameraData& eye, const GLTarget& target, int pad) {
    const GLTarget::PixelBox all = target.pixels();
    if (box.min.x > box.max.x) return {};
    glm::vec2 low(std::numeric_limits<float>::max());
    glm::vec2 high(-std::numeric_limits<float>::max());
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 at(
            (corner & 1) ? box.max.x : box.min.x,
            (corner & 2) ? box.max.y : box.min.y,
            (corner & 4) ? box.max.z : box.min.z
        );
        const glm::vec4 clip = eye.viewProjection * glm::vec4(at, 1.0f);
        if (clip.w <= glm::epsilon<float>()) return all;
        low  = glm::min(low, glm::vec2(clip) / clip.w);
        high = glm::max(high, glm::vec2(clip) / clip.w);
    }
    const glm::vec2  size(all.high);
    const glm::ivec2 from = glm::ivec2(glm::floor((low * 0.5f + 0.5f) * size)) - pad;
    const glm::ivec2 to   = glm::ivec2(glm::ceil((high * 0.5f + 0.5f) * size)) + pad;
    return {glm::clamp(from, all.low, all.high), glm::clamp(to, all.low, all.high)};
}

} // namespace

GLParticlePass::GLParticlePass()
    : m_shader("scene/particle")
    , m_strip("scene/particle/strip")
    , m_halfDepth("scene/particle/half_depth")
    , m_composite("scene/particle/composite") {}

GLParticlePass::~GLParticlePass() = default;

template <typename PositionOf>
void GLParticlePass::orderByDepth(const CameraData& eye, uint32_t count, PositionOf&& positionOf) {
    // By view depth: the quads face the view plane, and by distance a pair near the screen's edge sorts wrong.
    const glm::vec3 forward = glm::vec3(eye.invView[2]) * -1.0f;
    m_order.resize(count);
    for (uint32_t i = 0; i < count; ++i) m_order[i] = { glm::dot(positionOf(i) - eye.position, forward), i };
    std::sort(m_order.begin(), m_order.end(), [](const DepthOrder& a, const DepthOrder& b) {
        return a.depth > b.depth;
    });
}

template <typename KeyOf>
void GLParticlePass::orderByKey(uint32_t count, KeyOf&& keyOf) {
    m_byKey.resize(count);
    for (uint32_t i = 0; i < count; ++i) m_byKey[i] = i;
    // The index settles a tie, as std::stable_sort would without allocating a buffer each call.
    std::sort(m_byKey.begin(), m_byKey.end(), [&](uint32_t a, uint32_t b) {
        return std::pair(keyOf(a), a) < std::pair(keyOf(b), b);
    });
}

void GLParticlePass::sortBillboards(
    const CameraData& eye,
    const std::vector<ParticleData>& particles,
    bool byDepth
) {
    if (!byDepth) {
        // By texture: the blend is the same in any order.
        const auto textures = [&](uint32_t i) { return std::pair(
            particles[i].params.z,
            particles[i].uvNext.w
        ); };
        orderByKey(static_cast<uint32_t>(particles.size()), textures);
        m_sorted.resize(particles.size());
        for (size_t i = 0; i < m_byKey.size(); ++i) m_sorted[i] = particles[m_byKey[i]];
        return;
    }

    PROFILE_SCOPE("Particles/Sort");
    const auto at = [&](uint32_t i) { return glm::vec3(particles[i].positionSize); };
    orderByDepth(eye, static_cast<uint32_t>(particles.size()), at);

    m_sorted.resize(particles.size());
    for (size_t i = 0; i < m_order.size(); ++i) m_sorted[i] = particles[m_order[i].index];
}

bool GLParticlePass::bindTexture(
    GLFrameContext& ctx,
    Vkm::OpenGL::Shader& shader,
    float texture,
    float normalMap
) {
    // 0 is none. A failed texture shows the missing checker; one still loading answers false rather than flash a checker in the smoke.
    const auto bind = [&](float place, const char* flag, const char* layer, uint32_t slot) {
        const auto index = static_cast<size_t>(place);
        const bool listed = index > 0 && index <= ctx.view.lists.particleTextures.size();
        const TextureHandle handle = listed ? ctx.view.lists.particleTextures[index - 1] : TextureHandle{};
        const GLAssetTexture* image = listed ? ctx.mirror.getTexture(handle) : nullptr;
        const bool failed = listed && !image && ctx.mirror.textureFailed(handle);
        if (failed) image = &ctx.mirror.missingTexture();
        shader.setUniform1i(flag, image ? 1 : 0);
        if (image) {
            image->place().bind(slot);
            shader.setUniform1i(layer, static_cast<int>(image->place().layer));
        }
        return image || !listed;
    };
    if (!bind(texture, "u_textured", "u_spriteLayer", GLBindings::ParticleTextureSlots::SPRITE)) return false;
    // A normal map still loading is left out: the run is lit as a ball meanwhile.
    if (&shader == &m_shader) {
        bind(normalMap, "u_normalMapped", "u_normalMapLayer", GLBindings::ParticleTextureSlots::NORMAL);
    }
    return true;
}

void GLParticlePass::drawBillboards(GLFrameContext& ctx, const std::vector<ParticleData>& batch) {
    if (batch.empty()) return;

    const uint32_t count = static_cast<uint32_t>(batch.size());
    const uint32_t bytes = count * static_cast<uint32_t>(sizeof(ParticleData));

    // Into the frame's stream: one blend's batch does not wait on another's draws.
    const Vkm::OpenGL::BufferSpan instances = ctx.stream.write(batch.data(), bytes);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::PARTICLES, instances);

    // Attribute-less: the SSBO is read at gl_InstanceID plus u_firstInstance, a draw for each run of one texture and normal map.
    m_shader.bind();
    for (uint32_t first = 0; first < count;) {
        uint32_t end = first + 1;
        while (end < count && batch[end].params.z == batch[first].params.z
            && batch[end].uvNext.w == batch[first].uvNext.w) {
            ++end;
        }
        if (bindTexture(ctx, m_shader, batch[first].params.z, batch[first].uvNext.w)) {
            m_shader.setUniform1i("u_firstInstance", static_cast<int>(first));
            const auto run = static_cast<int32_t>(end - first);
            ctx.screenTri.array().drawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, run);
        }
        first = end;
    }
}

void GLParticlePass::drawStrips(
    GLFrameContext& ctx,
    const std::vector<ParticleStrip>& strips,
    const std::vector<StripPoint>& points,
    bool byDepth
) {
    if (strips.empty()) return;

    m_strips.clear();
    if (byDepth) {
        // By its head, the end nearest the emitter.
        const auto head = [&](uint32_t i) { return glm::vec3(points[strips[i].first].positionWidth); };
        orderByDepth(ctx.view.camera, static_cast<uint32_t>(strips.size()), head);
        for (const DepthOrder& order : m_order) m_strips.push_back(strips[order.index]);
    } else {
        orderByKey(static_cast<uint32_t>(strips.size()), [&](uint32_t i) { return strips[i].texture; });
        for (const uint32_t i : m_byKey) m_strips.push_back(strips[i]);
    }

    // Two vertices a point, numbered from the frame's first point.
    m_strip.bind();
    for (size_t first = 0; first < m_strips.size();) {
        size_t end = first;
        m_firsts.clear();
        m_counts.clear();
        while (end < m_strips.size() && m_strips[end].texture == m_strips[first].texture) {
            m_firsts.push_back(m_strips[end].first * 2);
            m_counts.push_back(m_strips[end].count * 2);
            ++end;
        }
        if (bindTexture(ctx, m_strip, m_strips[first].texture)) {
            const auto runs = static_cast<uint32_t>(m_firsts.size());
            ctx.screenTri.array().multiDrawArrays(GL_TRIANGLE_STRIP, m_firsts.data(), m_counts.data(), runs);
        }
        first = end;
    }
}

void GLParticlePass::drawBlend(
    GLFrameContext& ctx,
    ParticleBlend blend,
    const RenderView::SceneLists& lists
) {
    const ParticleLists& drawn = lists.particlesOf(blend);
    if (drawn.billboards.empty() && drawn.strips.empty()) return;
    const bool additive = blend == ParticleBlend::Additive;
    // Premultiplied, every blend alike: an additive particle covers nothing (shaders/opengl/scene/particle/shade.glsl).
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_shader.setUniform1i("u_blend", static_cast<int>(blend));
    m_strip.setUniform1i("u_blend", static_cast<int>(blend));

    sortBillboards(ctx.view.camera, drawn.billboards, !additive);
    drawBillboards(ctx, m_sorted);
    drawStrips(ctx, drawn.strips, lists.stripPoints, !additive);
}

void GLParticlePass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    const RenderView::SceneLists& lists = view.lists;
    bool billboards = false;
    for (const ParticleLists& blend : lists.particles) billboards = billboards || !blend.billboards.empty();

    // The stand-ins always draw the alpha ones at half size, to warm those programs, and leave the eye's choice alone.
    if (ctx.draw != GLFrameContext::Draw::StandIns) chooseSize(view, lists.particlesOf(ParticleBlend::Alpha).billboards);
    if (!billboards && lists.stripPoints.empty()) return;
    copyDepth(ctx, lists);

    // Every strip's points, once.
    if (!lists.stripPoints.empty()) {
        const std::vector<StripPoint>& strips = lists.stripPoints;
        const auto bytes = static_cast<uint32_t>(strips.size() * sizeof(StripPoint));
        const Vkm::OpenGL::BufferSpan points = ctx.stream.write(strips.data(), bytes);
        Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::STRIP_POINTS, points);
    }

    // Depth-tested, never depth-writing. A particle dims the reflection behind it as it dims the surface (shaders/opengl/scene/particle/shade.glsl).
    Vkm::OpenGL::setDepthWrite(false);
    setReflectRoughnessWritable(false);

    for (Vkm::OpenGL::Shader* program : {&m_shader, &m_strip}) {
        program->bind();
        bindFog(ctx, *program);
        bindAmbient(ctx, *program);
    }

    // For the lit particles (shaders/opengl/scene/particle/light.glsl).
    ctx.clusters.bind();
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);

    // Additive first (its blend is commutative), then alpha far to near, then what bends the scene as all of them left it.
    ctx.sceneHDR.bindForwardPass();
    Vkm::OpenGL::setBlending(true);
    drawBlend(ctx, ParticleBlend::Additive, lists);
    drawHalf(ctx, lists);
    drawBends(ctx, lists);
}

void GLParticlePass::copyDepth(GLFrameContext& ctx, const RenderView::SceneLists& lists) {
    // A copy, where they draw: the target's own depth is attached as they draw. One on the viewmodel layer does not fade.
    const RenderView& view = ctx.view;
    m_depthCopy.resize(view.sceneWidth(), view.sceneHeight(), 1, false);
    Math::AABB drawn = Math::AABB::empty();
    for (const ParticleLists& blend : lists.particles) {
        boundEyeDrawn(drawn, blend.billboards);
        boundEyeDrawn(drawn, blend.strips, lists.stripPoints);
    }
    m_depthCopy.blitDepthFrom(ctx.sceneHDR, pixelsOf(drawn, view.camera, m_depthCopy, 1));
    m_depthCopy.bindTexture(GLTarget::Attachment::Depth, GLBindings::PostTextureSlots::SCENE_DEPTH);
}

void GLParticlePass::drawBends(GLFrameContext& ctx, const RenderView::SceneLists& lists) {
    const RenderView& view     = ctx.view;
    const ParticleLists& bends = lists.particlesOf(ParticleBlend::Distortion);
    if (bends.billboards.empty() && bends.strips.empty()) return;

    // Into the scratch, only as far round the haze as the strongest bend reads (shaders/opengl/scene/particle/shade.glsl, writeBent).
    Math::AABB bent = Math::AABB::empty();
    // One on the viewmodel layer is drawn through another projection: all of it, then.
    const bool layeredCards  = boundEyeDrawn(bent, bends.billboards);
    const bool layeredStrips = boundEyeDrawn(bent, bends.strips, lists.stripPoints);
    const float height = static_cast<float>(view.sceneHeight());
    const int around = static_cast<int>(std::ceil(bendDistance(lists) * height)) + 1;
    ctx.scratch->resize(view.sceneWidth(), view.sceneHeight());
    const GLTarget::PixelBox read = layeredCards || layeredStrips
        ? ctx.scratch->pixels()
        : pixelsOf(bent, view.camera, *ctx.scratch, around);
    ctx.scratch->blitColorFrom(ctx.sceneHDR, read);
    ctx.scratch->bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::SCENE_COLOR);
    ctx.sceneHDR.bindForwardPass();  // the blit left the scratch bound
    drawBlend(ctx, ParticleBlend::Distortion, lists);
}

void GLParticlePass::chooseSize(const RenderView& view, const std::vector<ParticleData>& alpha) {
    const float covered = alpha.empty() ? 0.0f : screensCovered(view, alpha);
    const bool  wanted  = covered >= (m_halfSize ? FULL_RESOLUTION_COVER : HALF_RESOLUTION_COVER);
    if (wanted != m_halfSize && m_sizeHeld >= RESOLUTION_HOLD_FRAMES) {
        m_halfSize = wanted;
        m_sizeHeld = 0;
    }
    m_sizeHeld = std::min(m_sizeHeld + 1, RESOLUTION_HOLD_FRAMES);
}

void GLParticlePass::drawHalf(GLFrameContext& ctx, const RenderView::SceneLists& lists) {
    const RenderView& view     = ctx.view;
    const ParticleLists& alpha = lists.particlesOf(ParticleBlend::Alpha);
    if (alpha.billboards.empty() && alpha.strips.empty()) return;
    if (!m_halfSize && ctx.draw != GLFrameContext::Draw::StandIns) {
        drawBlend(ctx, ParticleBlend::Alpha, lists);
        return;
    }
    namespace Particle = GLBindings::ParticleTextureSlots;
    namespace Post     = GLBindings::PostTextureSlots;
    using Attachment   = GLTarget::Attachment;

    // The scene's depth at half size, and the color emptied, in one draw; its copy to fade on.
    const glm::uvec2 half = (glm::uvec2(view.sceneWidth(), view.sceneHeight()) + 1u) / 2u;
    m_half.resize(half.x, half.y, 1, false);
    m_halfDepthCopy.resize(half.x, half.y, 1, false);
    m_half.bind();
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setDepthFunc(GL_ALWAYS);
    Vkm::OpenGL::setDepthWrite(true);
    m_halfDepth.bind();
    ctx.screenTri.draw();
    m_halfDepthCopy.blitDepthFrom(m_half, m_half.pixels());
    m_halfDepthCopy.bindTexture(Attachment::Depth, Post::SCENE_DEPTH);

    // Drawn through a camera block of that size: fog reads the screen by the viewport.
    m_halfCamera.update(view.camera, glm::vec2(half));
    m_half.bind();
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST_EQUAL);
    Vkm::OpenGL::setDepthWrite(false);
    Vkm::OpenGL::setBlending(true);
    drawBlend(ctx, ParticleBlend::Alpha, lists);
    ctx.camera.bind();

    // Over the scene as one more particle, and back to the full-size depth for what draws after.
    ctx.sceneHDR.bindForwardPass();
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    Vkm::OpenGL::setDepthTest(false);
    m_depthCopy.bindTexture(Attachment::Depth, Post::SCENE_DEPTH);
    m_half.bindTexture(Attachment::Color, Particle::HALF_COLOR);
    m_halfDepthCopy.bindTexture(Attachment::Depth, Particle::HALF_DEPTH);
    m_composite.bind();
    ctx.screenTri.draw();
    Vkm::OpenGL::setDepthTest(true);
}

} // namespace Vkm::Engine
