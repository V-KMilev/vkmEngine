#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "editor/gl_preview.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "storage/light/gl_ibl.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "offline/capture/gl_scene_capture.h"
#include "pass/post/gl_composite_pass.h"
#include "storage/light/gl_shadow_atlas.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "convention/gl_shader_path.h"
#include "resource/resource_manager.h"
#include "system/render/editor_render_hooks.h"
#include "core/frame/camera_data.h"
#include "base/math/axes.h"
#include "base/math/aabb.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t SAMPLES_ACROSS = 2;     ///< The scene target's size over the picture's, each way: four samples a pixel.
constexpr uint32_t LARGEST_SCENE  = 4096;  ///< The longest side a scene target of its own takes; a larger picture gets fewer samples.

constexpr float GROUND_REACH  = 1.9f;   ///< Half the contact shadow's side, in the asset's radii.
constexpr float GROUND_HEIGHT = 0.75f;  ///< How far above the ground a thing still shades it, in the asset's radii.
constexpr float GROUND_BELOW  = 0.02f;  ///< How far under the ground the shadow's eye stands, in radii, so what lies on the ground is in front of it.

std::unique_ptr<Vkm::OpenGL::Texture> makePicture(
    const char* name,
    uint32_t width,
    uint32_t height,
    GLenum format,
    bool levels
) {
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = levels ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    const uint32_t chain = levels ? Vkm::OpenGL::mipCount(width, height) : 1;
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, format, width, height, 1, chain},
        sampling
    );
}

} // namespace

GLPreview::GLPreview() = default;

GLPreview::~GLPreview() = default;

void GLPreview::init() {
    m_composite = std::make_unique<Vkm::OpenGL::Shader>(
        "post/composite",
        std::vector<std::string>{"COVERAGE"}
    );
    m_stage     = std::make_unique<Vkm::OpenGL::Shader>(editorProgram("stage"));
    m_blur      = std::make_unique<Vkm::OpenGL::Shader>(editorProgram("ground"));
    m_swatch    = std::make_unique<Vkm::OpenGL::Shader>(editorProgram("swatch"));
    m_tri       = std::make_unique<GLScreenTriangle>();
    m_scratch.resize(SCENE_SIZE, SCENE_SIZE);
    m_display.resize(SCENE_SIZE, SCENE_SIZE);
    m_under.resize(GROUND_SIZE, GROUND_SIZE);

    const bool levels = true;
    m_across.texture = makePicture("preview_ground_across", GROUND_SIZE, GROUND_SIZE, GL_R8, !levels);
    m_ground.texture = makePicture("preview_ground", GROUND_SIZE, GROUND_SIZE, GL_R8, levels);
    m_across.fbo.attach(GL_COLOR_ATTACHMENT0, *m_across.texture);
    m_ground.fbo.attach(GL_COLOR_ATTACHMENT0, *m_ground.texture);
    if (!m_across.fbo.isComplete() || !m_ground.fbo.isComplete()) {
        LOG_ERROR("Preview ground framebuffer incomplete");
    }
}

bool GLPreview::thumbnail(uint32_t width, uint32_t height) {
    return width == height && width * SAMPLES_ACROSS <= SCENE_SIZE;
}

GLPreview::Entry& GLPreview::ensureEntry(uint64_t key, uint32_t width, uint32_t height, bool levels) {
    std::unique_ptr<Entry>& slot = m_entries[key];
    if (!slot) slot = std::make_unique<Entry>();
    Entry& e = *slot;
    if (e.width != width || e.height != height || e.levels != levels) {
        e.ldr = makePicture("preview_ldr", width, height, GL_RGBA8, levels);

        e.fbo.attach(GL_COLOR_ATTACHMENT0, *e.ldr);
        if (!e.fbo.isComplete()) {
            LOG_ERROR("Preview framebuffer incomplete (%ux%u)", width, height);
        }
        e.width  = width;
        e.height = height;
        e.levels = levels;
    }
    return e;
}

std::optional<Math::AABB> GLPreview::gather(
    const PreviewRequest& req,
    GLAssetMirror& mirror,
    const ResourceManager& resources
) {
    const size_t count = req.draws.size();
    m_object.models.resize(count);
    m_object.bounds.resize(count);
    m_object.draws.resize(count);
    m_object.skinFirst.assign(count, 0u);
    // They are none of the last request's, so every one goes up again.
    ++m_object.serial;
    m_object.visible.clear();
    m_bones.clear();
    m_opaque.clear();
    m_transparent.clear();
    Math::AABB drawn = Math::AABB::empty();
    for (size_t i = 0; i < count; ++i) {
        const PreviewDraw& draw = req.draws[i];
        if (!draw.mesh || !draw.material) return std::nullopt;
        mirror.ensureDrawn(draw.mesh, draw.material, resources);
        const GLMaterial* material = mirror.getMaterial(draw.material);
        if (!mirror.getMesh(draw.mesh) || !material) return std::nullopt;

        const MeshAsset& asset = resources.get(draw.mesh);
        Math::AABB box = Math::AABB::empty();
        box.expand(asset.bounds.min);
        box.expand(asset.bounds.max);
        const auto object = static_cast<uint32_t>(i);
        m_object.models[i] = draw.model;
        m_object.bounds[i] = box.valid() ? Math::transform(draw.model, box) : box;
        // Posed when the request brings a palette, which holds a bone for each its mesh is skinned to (PreviewDraw::bones).
        const bool posed = !asset.skin.empty() && !draw.bones.empty();
        const auto bones = posed ? static_cast<uint32_t>(draw.bones.size()) : 0u;
        m_object.draws[i]     = ObjectDraw{draw.mesh, draw.material, bones};
        m_object.skinFirst[i] = posed ? static_cast<uint32_t>(m_bones.size()) : 0u;
        if (posed) m_bones.insert(m_bones.end(), draw.bones.begin(), draw.bones.end());
        m_object.visible.push_back(object);
        if (m_object.bounds[i].valid()) drawn.expand(m_object.bounds[i]);
        (material->type() == MaterialType::Transparent ? m_transparent : m_opaque).push_back(object);
    }
    return drawn;
}

BatchSource GLPreview::batchSource(const GLBackend::PreviewParts& parts) const {
    return {m_object, parts.mirror, parts.stream, static_cast<uint32_t>(m_bones.size())};
}

void GLPreview::drawObjects(
    const GLBackend::PreviewParts& parts,
    const std::vector<uint32_t>& list,
    const LitInputs& lit,
    bool culled
) {
    // Drawn as the frame draws them: a layered material through its own program, a double-sided one from behind too.
    m_batcher.buildGrouped(list, batchSource(parts));
    LitRuns runs;
    runs.culled = culled;
    drawLit({parts.programs, parts.mirror}, m_batcher, lit, runs);
}

glm::mat4 GLPreview::drawGround(
    const GLBackend::PreviewParts& parts,
    const Shot& shot,
    const LitInputs& lit
) {

    // From under the ground, looking up: depth is then height above it, and what stands highest shades it least.
    const float     reach = shot.radius * GROUND_REACH;
    const float     below = shot.radius * GROUND_BELOW;
    const glm::vec3 under(shot.center.x, shot.box.min.y - below, shot.center.z);
    const glm::mat4 view       = glm::lookAt(under, under + Math::WORLD_UP, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat4 projection = glm::ortho(
        -reach,
        reach,
        -reach,
        reach,
        0.0f,
        below + shot.radius * GROUND_HEIGHT
    );
    m_camera.update(CameraData::from(view, projection, under), glm::vec2(static_cast<float>(GROUND_SIZE)));

    m_under.bind();
    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setBlending(false);
    m_under.clearDepth();
    const bool culled = true;
    drawObjects(parts, m_object.visible, lit, !culled);

    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    const float texel = 1.0f / static_cast<float>(GROUND_SIZE);
    m_blur->bind();
    m_across.fbo.bind();
    m_across.fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(GROUND_SIZE), static_cast<int32_t>(GROUND_SIZE));
    m_blur->setUniform1i("u_fromDepth", 1);
    m_blur->setUniform2fv("u_step", glm::vec2(texel, 0.0f));
    m_under.bindTexture(GLTarget::Attachment::Depth, GLBindings::PreviewTextureSlots::SOURCE);
    m_tri->draw();

    m_ground.fbo.bind();
    m_ground.fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    m_blur->setUniform1i("u_fromDepth", 0);
    m_blur->setUniform2fv("u_step", glm::vec2(0.0f, texel));
    m_across.texture->bindSlot(GLBindings::PreviewTextureSlots::SOURCE);
    m_tri->draw();
    m_ground.texture->generateMipmaps();

    return projection * view;
}

uint32_t GLPreview::render(
    const GLBackend::PreviewParts& parts,
    const PreviewScene& scene,
    const PreviewRequest& req,
    const ResourceManager& resources
) {
    if (req.draws.empty() || req.width == 0 || req.height == 0) return 0;
    if (!m_composite) init();

    // The studio's room, or under the sky the scene's: its sky, its sun and its exposure.
    const bool studio = !req.sky;
    if (studio && !m_studio.bake(parts)) return 0;

    const std::optional<Math::AABB> drawn = gather(req, parts.mirror, resources);
    if (!drawn) return 0;

    // Under the sky the scene's sun lights it, shadowless; a scene with none, or the studio, takes the request's lights.
    const bool sunlit = !studio && scene.sun;
    m_sun.clear();
    if (sunlit) {
        m_sun.push_back(*scene.sun);
        m_sun.front().shadows = LightShadows::None;
    }

    const Targets targets = targetsFor(req);
    Shot shot = shotOf(*drawn);
    m_camera.update(req.camera, glm::vec2(targets.size));
    // An empty slot view answers -1 for every light: a preview's lights cast no shadow.
    m_lights.update(sunlit ? m_sun : req.lights);
    const LitInputs lit = drawAsset(parts, scene, req, targets);

    shot.floor = studio && drawn->valid();
    if (shot.floor) shot.ground = drawGround(parts, shot, lit);

    // Tonemapped by the scene's composite shader at the scene target's size: no bloom and no grade. The studio is set for no exposure; the scene's sun for the scene's.
    GLCompositePass::Display shown;
    shown.tonemap  = scene.tonemap;
    shown.exposure = std::exp2(sunlit ? scene.exposure : 0.0f);
    shown.dither   = false;
    tonemap(parts, shown, targets);
    drawStage(req, targets, shot);

    // Whatever draws next draws into the window. GLBackend::render resets the GL state before every pass.
    parts.window.bind();
    return targets.entry.ldr->id();
}

GLPreview::Targets GLPreview::targetsFor(const PreviewRequest& req) {
    const bool thumb = thumbnail(req.width, req.height);
    Entry& entry     = ensureEntry(req.key, req.width, req.height, thumb);
    if (thumb) {
        entry.scene.reset();
        entry.display.reset();
        entry.behind.reset();
        return {entry, m_scratch, m_display, m_behind, glm::uvec2(SCENE_SIZE)};
    }
    const uint32_t   longest = std::max(req.width, req.height);
    const uint32_t   across  = longest * SAMPLES_ACROSS <= LARGEST_SCENE ? SAMPLES_ACROSS : 1u;
    const glm::uvec2 size    = glm::uvec2(req.width, req.height) * across;
    if (!entry.scene) {
        entry.scene   = std::make_unique<GLTarget>(GLTarget::Layout::ColorDepth);
        entry.display = std::make_unique<GLTarget>(GLTarget::Layout::Color, GL_RGBA8);
        entry.behind  = std::make_unique<GLTarget>(GLTarget::Layout::ColorDepth);
    }
    entry.scene->resize(size.x, size.y);
    entry.display->resize(size.x, size.y);
    return {entry, *entry.scene, *entry.display, *entry.behind, size};
}

GLPreview::Shot GLPreview::shotOf(const Math::AABB& drawn) {
    Shot shot;
    shot.box = drawn;
    if (drawn.valid()) {
        shot.center = drawn.center();
        shot.radius = std::max(0.001f, glm::length(drawn.max - drawn.min) * 0.5f);
    }
    return shot;
}

LitInputs GLPreview::drawAsset(
    const GLBackend::PreviewParts& parts,
    const PreviewScene& scene,
    const PreviewRequest& req,
    const Targets& targets
) {
    const GLIBL& ibl  = parts.ibl;
    const bool studio = !req.sky;

    // The target holds the asset alone: what it does not cover stays nothing, for the backdrop laid under it after the tonemap.
    targets.scene.clearForFrame();
    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setBlending(false);

    // The sky fills the picture, drawn first so a transparent material blends over it. Before its bake finishes the backdrop shows.
    const bool sky = !studio && ibl.isReady();
    if (sky) {
        ibl.bindEnvCube(GLBindings::IBLTextureSlots::ENV_CUBE);
        parts.capture.drawSky(req.camera.projection, scene.skyIntensity);
    }

    // Never read, as preview lights are shadowless, but the driver validates every declared sampler at draw time.
    parts.shadows.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);

    // A posed mesh reads its bones from the preview's own palette; the frame binds its own again.
    const bool posed = !m_bones.empty();
    m_skin.update(posed ? &m_bones : nullptr, parts.stream);
    if (posed) m_skin.bind();
    m_objectBuffer.upload(m_object, false, parts.stream);
    m_objectBuffer.bind();

    // The studio's room where the sky's cubes are read, or the scene's sky at its own strength; none of the frame's inputs, which describe its eye.
    LitInputs lit;
    lit.ibl          = studio || sky;
    lit.iblIntensity = studio ? 1.0f : scene.skyIntensity;
    if (studio) {
        m_studio.bind();
    } else if (sky) {
        ibl.bindIrradiance(GLBindings::IBLTextureSlots::IRRADIANCE);
        ibl.bindPrefilter(GLBindings::IBLTextureSlots::PREFILTER);
    }
    ibl.bindBrdf(GLBindings::IBLTextureSlots::BRDF_LUT);
    drawGathered(parts, req, targets, lit);
    return lit;
}

void GLPreview::drawGathered(
    const GLBackend::PreviewParts& parts,
    const PreviewRequest& req,
    const Targets& targets,
    LitInputs lit
) {
    Vkm::OpenGL::setCullFace(GL_BACK);
    const bool culled = true;
    drawObjects(parts, m_opaque, lit, culled);
    if (m_transparent.empty()) return;

    const auto refracts = [&](uint32_t object) {
        return parts.mirror.getMaterial(m_object.draws[object].material)->refracts();
    };
    lit.sceneColor = std::any_of(m_transparent.begin(), m_transparent.end(), refracts);
    if (lit.sceneColor) copyBehind(parts, req, targets);

    // Depth-tested against the opaque parts but not written, so no clear part hides another.
    m_batcher.buildBackToFront(m_transparent, batchSource(parts), req.camera.position);
    LitRuns runs;
    runs.blended = true;
    Vkm::OpenGL::setDepthWrite(false);

    // A part's color over what is behind it, then its coverage alone: one blend would square its alpha.
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setColorMask(true, true, true, false);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    drawLit({parts.programs, parts.mirror}, m_batcher, lit, runs);
    Vkm::OpenGL::setColorMask(false, false, false, true);
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawLit({parts.programs, parts.mirror}, m_batcher, lit, runs);
    Vkm::OpenGL::setColorMask(true, true, true, true);
    Vkm::OpenGL::setBlending(false);
}

void GLPreview::copyBehind(
    const GLBackend::PreviewParts& parts,
    const PreviewRequest& req,
    const Targets& targets
) {
    GLTarget& behind = targets.behind;
    behind.resize(targets.size.x, targets.size.y);
    behind.blitColorFrom(targets.scene, behind.pixels());
    // Where nothing is drawn, the room: the scene target leaves those pixels to the backdrop. Under a sky, the sky is there already.
    if (!req.sky) {
        behind.blitDepthFrom(targets.scene, behind.pixels());
        behind.bind();
        parts.capture.drawSky(req.camera.projection);
    }
    targets.scene.bind();
    behind.bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::SCENE_COLOR);
}

void GLPreview::tonemap(
    const GLBackend::PreviewParts& parts,
    const GLCompositePass::Display& shown,
    const Targets& targets
) {
    targets.display.bind();
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    GLCompositePass::bindDisplay(*m_composite, shown, parts.shadows);
    m_composite->setUniform1i("u_hasFog", 0);
    targets.scene.bindTexture(GLTarget::Attachment::Color, GLBindings::CompositeTextureSlots::SCENE);
    m_tri->draw();
}

void GLPreview::drawStage(const PreviewRequest& req, const Targets& targets, const Shot& shot) {
    Entry& entry = targets.entry;
    entry.fbo.bind();
    entry.fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(entry.width), static_cast<int32_t>(entry.height));
    m_stage->bind();
    m_stage->setUniformMatrix4fv("u_invViewProjection", req.camera.invViewProj);
    m_stage->setUniform3fv("u_eye", req.camera.position);
    m_stage->setUniformMatrix4fv("u_groundProjection", shot.ground);
    m_stage->setUniform1f("u_groundHeight", shot.box.min.y);
    m_stage->setUniform3fv("u_center", shot.center);
    m_stage->setUniform1f("u_radius", shot.radius);
    m_stage->setUniform3fv("u_backdrop", req.backdrop.edge);
    m_stage->setUniform3fv("u_glow", req.backdrop.glow);
    m_stage->setUniform3fv("u_pool", req.backdrop.floor);
    m_stage->setUniform1f("u_floor", shot.floor ? 1.0f : 0.0f);
    m_stage->setUniform1f("u_aspect", static_cast<float>(req.width) / static_cast<float>(req.height));
    targets.display.bindTexture(GLTarget::Attachment::Color, GLBindings::PreviewTextureSlots::SOURCE);
    m_ground.texture->bindSlot(GLBindings::PreviewTextureSlots::GROUND);
    m_tri->draw();
    if (entry.levels) entry.ldr->generateMipmaps();
}

uint32_t GLPreview::upload(uint64_t key, uint32_t side, const std::vector<uint8_t>& pixels) {
    if (side == 0 || pixels.size() != static_cast<size_t>(side) * side * 4) {
        LOG_ERROR("Preview picture of %zu bytes is not %u pixels square", pixels.size(), side);
        return 0;
    }
    Entry& entry = ensureEntry(key, side, side, true);
    entry.scene.reset();
    entry.display.reset();
    entry.behind.reset();
    entry.ldr->upload(0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    entry.ldr->generateMipmaps();
    return entry.ldr->id();
}

uint32_t GLPreview::renderTexture(
    const GLBackend::PreviewParts& parts,
    const TexturePictureRequest& request,
    const GLTexturePlace& image,
    TextureUsage usage
) {
    if (!m_composite) init();
    const bool levels = thumbnail(request.width, request.height);
    Entry& entry = ensureEntry(request.key, request.width, request.height, levels);
    entry.scene.reset();
    entry.display.reset();
    entry.behind.reset();

    entry.fbo.bind();
    entry.fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(request.width), static_cast<int32_t>(request.height));
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setFaceCulling(false);
    m_swatch->bind();
    m_swatch->setUniform4fv("u_rect", request.rect);
    m_swatch->setUniform4fv("u_channels", glm::vec4(request.channels));
    m_swatch->setUniform1i("u_encode", usage == TextureUsage::Color ? 1 : 0);
    m_swatch->setUniform1i("u_normal", usage == TextureUsage::Normal ? 1 : 0);
    m_swatch->setUniform2fv("u_checks", request.checks);
    m_swatch->setUniform3fv("u_checkDark", request.checkDark);
    m_swatch->setUniform3fv("u_checkLight", request.checkLight);
    m_swatch->setUniform4fv("u_around", request.around);
    image.bind(GLBindings::PreviewTextureSlots::SOURCE);
    m_swatch->setUniform1i("u_imageLayer", static_cast<int>(image.layer));
    m_tri->draw();
    if (entry.levels) entry.ldr->generateMipmaps();

    // Whatever draws next draws into the window.
    parts.window.bind();
    return entry.ldr->id();
}

bool GLPreview::read(uint64_t key) {
    const auto it = m_entries.find(key);
    if (it == m_entries.end() || !it->second->ldr || it->second->width != it->second->height) return false;
    const auto free = std::find_if(m_readers.begin(), m_readers.end(), [](const Reader& r) { return !r.busy; });
    Reader* reader = free != m_readers.end() ? &*free : &m_readers.emplace_back();

    const Entry&   entry = *it->second;
    const uint32_t side  = entry.width;
    const uint32_t bytes = side * side * 4;
    if (!reader->landing || reader->landing->size() != bytes) {
        reader->landing = std::make_unique<Vkm::OpenGL::ReadbackBuffer>("preview_read", bytes);
    }
    // An RGBA8 picture read as the bytes it holds, rows bottom-up as it was laid: drawn through a framebuffer, which GL orders before the read.
    reader->landing->capture(*entry.ldr, 0, 0, GL_RGBA, GL_UNSIGNED_BYTE);

    reader->key  = key;
    reader->side = side;
    reader->busy = true;
    return true;
}

bool GLPreview::collect(PictureRead& read) {
    for (Reader& reader : m_readers) {
        if (!reader.busy || !reader.landing->arrived()) continue;
        const auto* texels = static_cast<const uint8_t*>(reader.landing->data());
        read.key  = reader.key;
        read.side = reader.side;
        read.pixels.assign(texels, texels + reader.landing->size());
        reader.busy = false;
        return true;
    }
    return false;
}

uint32_t GLPreview::texture(uint64_t key) const {
    auto it = m_entries.find(key);
    return (it != m_entries.end() && it->second->ldr) ? it->second->ldr->id() : 0;
}

void GLPreview::release(uint64_t key) {
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return;
    m_released.push_back(std::move(it->second));
    m_entries.erase(it);
}

void GLPreview::releaseAll() {
    for (auto& [key, entry] : m_entries) m_released.push_back(std::move(entry));
    m_entries.clear();
}

} // namespace Vkm::Engine
