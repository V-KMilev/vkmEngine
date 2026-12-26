#include "pass/scene/gl_particle_pass.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_log/assert.h"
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
#include "frame/gl_screen_box.h"
#include "gl_screen_triangle.h"
#include "storage/light/gl_shadow_atlas.h"
#include "storage/light/gl_cluster_grid.h"
#include "base/math/aabb.h"
#include "base/profiler.h"
#include "ecs/component/effect/particle_emitter.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

bool drawsAny(const RenderView::SceneLists& lists) {
    const auto shows = [](const ParticleLists& blend) { return !blend.billboards.empty() || !blend.strips.empty(); };
    return std::any_of(lists.particles.begin(), lists.particles.end(), shows);
}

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
    if (box.min.x > box.max.x) return {};
    const GLTarget::PixelBox all = target.pixels();
    const GLScreenBox seen = GLScreenBox::of(box, eye.view, eye.viewProjection);
    // Clamped before it is whole pixels: a corner just before the eye is seen farther off than an int holds.
    const auto pixel = [size = glm::vec2(all.high), past = static_cast<float>(pad)](const glm::vec2& at) {
        return glm::clamp((at * 0.5f + 0.5f) * size, glm::vec2(-past), size + past);
    };
    const glm::ivec2 from = glm::ivec2(glm::floor(pixel(seen.low))) - pad;
    const glm::ivec2 to   = glm::ivec2(glm::ceil(pixel(seen.high))) + pad;
    return {glm::clamp(from, all.low, all.high), glm::clamp(to, all.low, all.high)};
}

Math::AABB boxOf(const ParticleLists& drawn) {
    Math::AABB box = Math::AABB::empty();
    for (const Math::AABB& emitter : drawn.boxes) box.expand(emitter);
    return box;
}

} // namespace

GLParticlePass::GLParticlePass()
    : m_shader("scene/particle")
    , m_strip("scene/particle/strip")
    , m_halfDepth("scene/particle/half_depth")
    , m_composite("scene/particle/composite") {}

GLParticlePass::~GLParticlePass() = default;

void GLParticlePass::prepare(const RenderView& view, bool choosesSize) {
    // A batch from a frame that threw before its pass may still run, and it reads what this one writes.
    Platform::waitForBatch(m_ordering);
    m_preparing   = &view;
    m_choosesSize = choosesSize;
    if (drawsAny(view.lists)) {
        Platform::addBatch(m_ordering, m_ordered.size());
        return;
    }
    // Empty lists take no time to order, so no worker is woken for them.
    for (size_t blend = 0; blend < m_ordered.size(); ++blend) m_orderTask(blend);
}

void GLParticlePass::prepareBlend(ParticleBlend blend) {
    PROFILE_SCOPE("Particles/Order");
    const RenderView& view = *m_preparing;
    const RenderView::SceneLists& lists = view.lists;
    const ParticleLists& drawn = lists.particlesOf(blend);
    Ordered& ordered = m_ordered[static_cast<size_t>(blend)];

    // Additive in any order, as its blend is commutative; the others far to near.
    const bool byDepth = blend != ParticleBlend::Additive;
    sortBillboards(ordered, view.camera, drawn.billboards, byDepth);
    listRuns(ordered);
    sortStrips(ordered, view.camera, drawn.strips, lists.stripPoints, byDepth);

    if (blend == ParticleBlend::Alpha && m_choosesSize) chooseSize(view, drawn.billboards);
    if (blend == ParticleBlend::Distortion)             m_bendDistance = bendDistance(lists);
}

template <typename PositionOf>
void GLParticlePass::orderByDepth(
    std::vector<DepthOrder>& order,
    const CameraData& eye,
    uint32_t count,
    PositionOf&& positionOf
) {
    // By view depth: the quads face the view plane, and by distance a pair near the screen's edge sorts wrong.
    const glm::vec3 forward = glm::vec3(eye.invView[2]) * -1.0f;
    order.resize(count);
    for (uint32_t i = 0; i < count; ++i) order[i] = { glm::dot(positionOf(i) - eye.position, forward), i };
    // The index settles a tie, as std::stable_sort would without allocating a buffer each call.
    std::sort(order.begin(), order.end(), [](const DepthOrder& a, const DepthOrder& b) {
        return a.depth != b.depth ? a.depth > b.depth : a.index < b.index;
    });
}

template <typename KeyOf>
void GLParticlePass::orderByKey(std::vector<uint32_t>& order, uint32_t count, KeyOf&& keyOf) {
    order.resize(count);
    for (uint32_t i = 0; i < count; ++i) order[i] = i;
    // The index settles a tie, as in orderByDepth().
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return std::pair(keyOf(a), a) < std::pair(keyOf(b), b);
    });
}

void GLParticlePass::sortBillboards(
    Ordered& ordered,
    const CameraData& eye,
    const std::vector<ParticleData>& particles,
    bool byDepth
) {
    const auto count = static_cast<uint32_t>(particles.size());
    ordered.billboards.resize(count);
    if (!byDepth) {
        // By texture: the blend is the same in any order.
        const auto textures = [&](uint32_t i) { return std::pair(
            particles[i].params.z,
            particles[i].uvNext.w
        ); };
        orderByKey(ordered.byKey, count, textures);
        for (uint32_t i = 0; i < count; ++i) ordered.billboards[i] = particles[ordered.byKey[i]];
        return;
    }

    PROFILE_SCOPE("Particles/Sort");
    const auto at = [&](uint32_t i) { return glm::vec3(particles[i].positionSize); };
    orderByDepth(ordered.byDepth, eye, count, at);
    for (uint32_t i = 0; i < count; ++i) ordered.billboards[i] = particles[ordered.byDepth[i].index];
}

void GLParticlePass::listRuns(Ordered& ordered) {
    std::vector<Run>& runs = ordered.runs;
    runs.clear();
    for (uint32_t i = 0; i < ordered.billboards.size(); ++i) {
        const ParticleData& p = ordered.billboards[i];
        if (runs.empty() || runs.back().texture != p.params.z || runs.back().normalMap != p.uvNext.w) {
            runs.push_back({i, 0, p.params.z, p.uvNext.w});
        }
        ++runs.back().count;
    }
}

void GLParticlePass::sortStrips(
    Ordered& ordered,
    const CameraData& eye,
    const std::vector<ParticleStrip>& strips,
    const std::vector<StripPoint>& points,
    bool byDepth
) {
    const auto count = static_cast<uint32_t>(strips.size());
    ordered.strips.resize(count);
    if (byDepth) {
        // By its head, the end nearest the emitter.
        const auto head = [&](uint32_t i) { return glm::vec3(points[strips[i].first].positionWidth); };
        orderByDepth(ordered.byDepth, eye, count, head);
        for (uint32_t i = 0; i < count; ++i) ordered.strips[i] = strips[ordered.byDepth[i].index];
    } else {
        orderByKey(ordered.byKey, count, [&](uint32_t i) { return strips[i].texture; });
        for (uint32_t i = 0; i < count; ++i) ordered.strips[i] = strips[ordered.byKey[i]];
    }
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

void GLParticlePass::drawBillboards(GLFrameContext& ctx, const Ordered& ordered) {
    if (ordered.billboards.empty()) return;
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::PARTICLES, ordered.instances);

    // Attribute-less: the SSBO is read at gl_InstanceID plus u_firstInstance.
    m_shader.bind();
    for (const Run& run : ordered.runs) {
        if (!bindTexture(ctx, m_shader, run.texture, run.normalMap)) continue;
        m_shader.setUniform1i("u_firstInstance", static_cast<int>(run.first));
        ctx.screenTri.array().drawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<int32_t>(run.count));
    }
}

void GLParticlePass::drawStrips(GLFrameContext& ctx, const std::vector<ParticleStrip>& strips) {
    if (strips.empty()) return;

    // Two vertices a point, numbered from the frame's first point.
    m_strip.bind();
    for (size_t first = 0; first < strips.size();) {
        size_t end = first;
        m_firsts.clear();
        m_counts.clear();
        while (end < strips.size() && strips[end].texture == strips[first].texture) {
            m_firsts.push_back(strips[end].first * 2);
            m_counts.push_back(strips[end].count * 2);
            ++end;
        }
        if (bindTexture(ctx, m_strip, strips[first].texture)) {
            const auto runs = static_cast<uint32_t>(m_firsts.size());
            ctx.screenTri.array().multiDrawArrays(GL_TRIANGLE_STRIP, m_firsts.data(), m_counts.data(), runs);
        }
        first = end;
    }
}

void GLParticlePass::drawBlend(GLFrameContext& ctx, ParticleBlend blend) {
    const Ordered& ordered = m_ordered[static_cast<size_t>(blend)];
    if (ordered.billboards.empty() && ordered.strips.empty()) return;
    // Premultiplied, every blend alike: an additive particle covers nothing (shaders/opengl/scene/particle/shade.glsl).
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_shader.setUniform1i("u_blend", static_cast<int>(blend));
    m_strip.setUniform1i("u_blend", static_cast<int>(blend));

    drawBillboards(ctx, ordered);
    drawStrips(ctx, ordered.strips);
}

void GLParticlePass::drawBehind(GLFrameContext& ctx) {
    draw(ctx, ctx.sceneRender, Shown::Behind);
}

void GLParticlePass::execute(GLFrameContext& ctx) {
    draw(ctx, ctx.sceneHDR, ctx.seeThroughDepth ? Shown::Before : Shown::All);
    m_preparing = nullptr;
}

void GLParticlePass::draw(GLFrameContext& ctx, GLTarget& scene, Shown shown) {
    const RenderView& view = ctx.view;
    VKM_ASSERT(m_preparing == &view, "GLParticlePass draws without prepare() for its view");
    Platform::waitForBatch(m_ordering);
    if (!drawsAny(view.lists)) return;

    if (shown != Shown::Before) {
        copyDepth(ctx, scene);
        upload(ctx);
    }
    m_depthCopy.bindTexture(GLTarget::Attachment::Depth, GLBindings::PostTextureSlots::SCENE_DEPTH);
    if (ctx.seeThroughDepth) {
        ctx.seeThroughDepth->bindTexture(GLTarget::Attachment::Depth, GLBindings::ParticleTextureSlots::SEE_THROUGH);
    }
    if (m_stripPoints) {
        Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::STRIP_POINTS, m_stripPoints);
    }

    // Depth-tested, never depth-writing. A particle dims the reflection behind it as it dims the surface (shaders/opengl/scene/particle/shade.glsl).
    Vkm::OpenGL::setDepthWrite(false);
    protectReflectRoughness();

    for (Vkm::OpenGL::Shader* program : {&m_shader, &m_strip}) {
        program->bind();
        bindFog(ctx).set(*program);
        bindAmbient(ctx).set(*program);
    }
    for (Vkm::OpenGL::Shader* program : {&m_shader, &m_strip, &m_composite}) {
        program->setUniform1i("u_shown", static_cast<int>(shown));
    }

    // For the lit particles (shaders/opengl/scene/particle/light.glsl).
    ctx.clusters.bind();
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);

    // Additive first (its blend is commutative), then alpha far to near, then what bends the scene as all of them left it.
    scene.bindForwardPass();
    Vkm::OpenGL::setBlending(true);
    drawBlend(ctx, ParticleBlend::Additive);
    drawAlpha(ctx, scene);
    drawBends(ctx, scene);
}

void GLParticlePass::copyDepth(GLFrameContext& ctx, const GLTarget& scene) {
    // A copy, where they draw: the target's own depth is attached as they draw. One on the viewmodel layer does not fade, but at half size it is tested against the copy, and it is drawn through another projection: all of it, then.
    const RenderView& view = ctx.view;
    m_depthCopy.resize(view.sceneWidth(), view.sceneHeight(), 1, false);
    Math::AABB drawn = Math::AABB::empty();
    for (const ParticleLists& blend : view.lists.particles) drawn.expand(boxOf(blend));
    const bool layered = m_halfSize && view.lists.particlesOf(ParticleBlend::Alpha).viewmodel;
    const GLTarget::PixelBox read = layered
        ? m_depthCopy.pixels()
        : pixelsOf(drawn, view.camera, m_depthCopy, 1);
    m_depthCopy.blitDepthFrom(scene, read);
}

void GLParticlePass::upload(GLFrameContext& ctx) {
    // Into the frame's stream: one blend's batch does not wait on another's draws.
    const auto send = [&](const auto& items) {
        const auto bytes = static_cast<uint32_t>(items.size() * sizeof(items[0]));
        return bytes > 0 ? ctx.stream.write(items.data(), bytes) : Vkm::OpenGL::BufferSpan{};
    };
    for (Ordered& blend : m_ordered) blend.instances = send(blend.billboards);
    m_stripPoints = send(ctx.view.lists.stripPoints);
}

void GLParticlePass::drawBends(GLFrameContext& ctx, GLTarget& scene) {
    const RenderView& view     = ctx.view;
    const ParticleLists& bends = view.lists.particlesOf(ParticleBlend::Distortion);
    if (bends.billboards.empty() && bends.strips.empty()) return;

    // Into the scratch, only as far round the haze as the strongest bend reads (shaders/opengl/scene/particle/shade.glsl, writeBent). One on the viewmodel layer is drawn through another projection: all of it, then.
    const float height = static_cast<float>(view.sceneHeight());
    const int around   = static_cast<int>(std::ceil(m_bendDistance * height)) + 1;
    ctx.scratch->resize(view.sceneWidth(), view.sceneHeight());
    const GLTarget::PixelBox read = bends.viewmodel
        ? ctx.scratch->pixels()
        : pixelsOf(boxOf(bends), view.camera, *ctx.scratch, around);
    ctx.scratch->blitColorFrom(scene, read);
    ctx.scratch->bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::SCENE_COLOR);
    scene.bindForwardPass();  // the blit left the scratch bound
    drawBlend(ctx, ParticleBlend::Distortion);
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

void GLParticlePass::drawAlpha(GLFrameContext& ctx, GLTarget& scene) {
    const RenderView& view = ctx.view;
    const Ordered& alpha   = m_ordered[static_cast<size_t>(ParticleBlend::Alpha)];
    if (alpha.billboards.empty() && alpha.strips.empty()) return;
    const bool standIns = ctx.draw == GLFrameContext::Draw::StandIns;
    if (!m_halfSize || standIns) drawBlend(ctx, ParticleBlend::Alpha);
    if (!m_halfSize && !standIns) return;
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
    drawBlend(ctx, ParticleBlend::Alpha);
    ctx.camera.bind();

    // Over the scene as one more particle, and back to the full-size depth for what draws after.
    scene.bindForwardPass();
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
