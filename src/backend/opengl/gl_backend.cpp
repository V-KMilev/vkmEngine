#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "gl_backend.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/debug.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/core/version.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_platform/window/window.h"

#include "pass/gl_frame_context.h"
#include "pass/gl_pass.h"
#include "gl_profiler.h"
#include "gl_window_surface.h"
#include "asset/gl_material.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_depth.h"
#include "gl_shader_constants.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "ecs/settings/environment.h"
#include "resource/resource_manager.h"
#include "resource/asset/material_asset.h"
#include "system/render/render_view.h"
#include "system/render/data/light_data.h"
#include "storage/gl_held_objects.h"

namespace Vkm::Engine {

std::unique_ptr<Platform::WindowSurface> GLBackend::windowSurface() {
    return std::make_unique<GLWindowSurface>();
}

GLBackend::ConstantsInstalled::ConstantsInstalled() {
    Vkm::OpenGL::setShaderSources(shaderSources());
}

GLBackend::ChromeBuilt::ChromeBuilt() {
    while (Vkm::OpenGL::checkNextShader()) {}
}

namespace {

std::chrono::nanoseconds sinceLastFrame(const RenderView& view) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<float>(view.frameSeconds));
}

// The window shows nothing before the splash: the engine answers the desktop before its first frame (Engine::begin).
void presentBlack(Vkm::OpenGL::FrameBuffer& surface, Platform::Window& window) {
    if (window.width() == 0 || window.height() == 0) return;
    surface.bind();
    Vkm::OpenGL::setViewport(0, 0, window.width(), window.height());
    Vkm::OpenGL::setColorMask(true, true, true, true);
    surface.clearColor(0, glm::vec4(0.0f));
    window.present();
}

// Whether this GPU holds what the renderer asks of it, saying in one line what it lacks.
bool meetsLimits() {
    // Every unit gl_bindings.h numbers must exist in each stage that samples, or a sampler past the last reads black. Vertex stages sample too.
    const int32_t units = std::min({
        Vkm::OpenGL::integer(GL_MAX_TEXTURE_IMAGE_UNITS),
        Vkm::OpenGL::integer(GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS),
        Vkm::OpenGL::integer(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS),
    });
    if (units <= static_cast<int32_t>(GLBindings::highestTextureUnit())) {
        LOG_ERROR("This GPU samples %d texture units a stage; the renderer binds up to %u", units, GLBindings::highestTextureUnit() + 1);
        return false;
    }

    // Likewise every storage-buffer binding point it numbers.
    const int32_t storageBindings = Vkm::OpenGL::integer(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS);
    if (storageBindings <= static_cast<int32_t>(GLBindings::highestSSBOBinding())) {
        LOG_ERROR("This GPU has %d storage-buffer binding points; the renderer binds up to %u", storageBindings, GLBindings::highestSSBOBinding() + 1);
        return false;
    }

    // Likewise the storage blocks its programs declare, in one stage and in one program's stages together.
    const int32_t stageBlocks = std::min({
        Vkm::OpenGL::integer(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS),
        Vkm::OpenGL::integer(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS),
        Vkm::OpenGL::integer(GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS),
    });
    const int32_t programBlocks = Vkm::OpenGL::integer(GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS);
    const bool blocksEnough     = stageBlocks >= static_cast<int32_t>(GLBackend::MOST_STAGE_STORAGE_BLOCKS)
        && programBlocks >= static_cast<int32_t>(GLBackend::MOST_PROGRAM_STORAGE_BLOCKS);
    if (!blocksEnough) {
        LOG_ERROR("This GPU allows %d storage blocks a stage and %d a program; the renderer declares up to %u and %u", stageBlocks, programBlocks, GLBackend::MOST_STAGE_STORAGE_BLOCKS, GLBackend::MOST_PROGRAM_STORAGE_BLOCKS);
        return false;
    }

    const int32_t textureEdge = Vkm::OpenGL::integer(GL_MAX_TEXTURE_SIZE);
    if (textureEdge < static_cast<int32_t>(MAX_TEXTURE_EDGE)) {
        LOG_ERROR("This GPU's textures are at most %d texels across; the engine bakes up to %u", textureEdge, MAX_TEXTURE_EDGE);
        return false;
    }

    return true;
}

} // namespace

GLBackend::GLBackend()
    : m_sceneCapture(m_unitCube, m_forwardPrograms, m_skyProgram)
    , m_cubeConvolver(m_unitCube)
    , m_irradianceBaker(m_sceneCapture, m_volumeShadow, m_irradiance, m_ibl)
    , m_passes{{
        {"Water",        m_waterPass},
        {"DepthPrepass", m_depthPrepass},
        {"ResolveDepth", m_resolveDepthPass},
        {"GTAO",         m_gtaoPass},
        {"ClusterCull",  m_clusterPass},
        {"Decals",       m_decalPass},
        {"Shadow",       m_shadowPass},
        {"FogCompute",   m_fogPass},
        {"Atmosphere",   m_atmospherePass},
        {"Skybox",       m_skyboxPass},
        {"Forward",      m_forwardPass},
        {"UnderGlass",   m_underGlassPass},
        {"Transparent",  m_transparentPass},
        {"Outline",      m_outlinePass},
        {"ResolveColor", m_resolveColorPass},
        {"Particles",    m_particlePass},
        {"Weather",      m_weatherPass},
        {"Reflections",  m_reflectionPass},
        {"Exposure",     m_exposurePass},
        {"Bloom",        m_bloomPass},
        {"Composite",    m_compositePass},
        {"Upscale",      m_upscalePass},
        {"Grid",         m_gridPass},
        {"DebugLines",   m_debugDrawPass},
        {"UI",           m_uiPass},
        {"Splash",       m_splashPass},
        {"Loading",      m_loadingPass}
    }}
{
    m_programLane.add({*this, &GLBackend::programsNext, &GLBackend::programsRun}, 0, "Render/Programs");
    m_imageLane.add({*this, &GLBackend::imagesNext, &GLBackend::imagesRun}, 0, "Render/Images");
    // First, as the fills wait for it.
    m_assetLane.add({m_spent, &GLSpentTextures::next, &GLSpentTextures::run}, 0, "Render/Spent");
    m_assetLane.add(m_mirror.uploadsJob(), 2, "Render/Uploads");
    m_assetLane.add(m_mirror.fillsJob(), 2, "Render/Fills");
    m_lane.add({*this, &GLBackend::columnsNext, &GLBackend::columnsRun}, 0, "Render/Columns");
    m_lane.add({m_sky.clouds(), &GLClouds::next, &GLClouds::run}, 1, "Render/Clouds");
    m_lane.add({m_sky, &GLSky::next, &GLSky::run}, 1, "Render/Sky");
    m_lane.add({*this, &GLBackend::snowNext, &GLBackend::snowRun}, 1, "Render/Snow");
    m_lane.add({*this, &GLBackend::standInsNext, &GLBackend::standInsRun}, 3, "Render/StandIns");
    m_lane.add({*this, &GLBackend::objectsNext, &GLBackend::objectsRun}, 3, "Render/Objects");
    m_lane.add({*this, &GLBackend::placesNext, &GLBackend::placesRun}, 3, "Render/Places");
    m_lane.add({*this, &GLBackend::warmingNext, &GLBackend::warmingRun}, 3, "Render/Warming");
    m_bakeLane.add({*this, &GLBackend::volumeNext, &GLBackend::volumeRun}, 0, "Render/Volume");
    m_bakeLane.add({*this, &GLBackend::lightmapsNext, &GLBackend::lightmapsRun}, 0, "Render/Lightmaps");
    m_bakeLane.add({*this, &GLBackend::probesNext, &GLBackend::probesRun}, 0, "Render/Probes");
}

GLBackend::~GLBackend() = default;

bool GLBackend::init(Platform::Window* window) {
    // The window has made the context current and loaded OpenGL.
    PROFILE_GPU_CONTEXT();

    if (!meetsLimits()) return false;

    Vkm::OpenGL::setDefaultState(GLDepth::EYE_TEST_EQUAL, GL_NONE);

    // Clip z in 0..w, as convention/gl_depth.h states.
    Vkm::OpenGL::setClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);

    // A linear read near a face edge filters into the next face; without it a cube shows seams.
    Vkm::OpenGL::setSeamlessCubes(true);

    // A host with no window draws off screen.
    if (window) presentBlack(m_window, *window);

    const std::string version = Vkm::OpenGL::versionString();
    BackendInfo info;
    info.api    = version.empty() ? "OpenGL" : "OpenGL " + version;
    info.device = Vkm::OpenGL::rendererString();
    LOG_INFO("%s on %s", info.api.c_str(), info.device.c_str());
    setInfo(std::move(info));

    return true;
}

void GLBackend::render(const RenderView& view, const ResourceManager& resources) {
    m_work = view.work;
    // No pixels: the stream's frame still ends, as a preview may have written into it.
    if (view.viewportWidth == 0 || view.viewportHeight == 0) {
        // An editor's previews need the programs too.
        programsReady(view);
        m_kind = FrameKind::Empty;
        m_inUse.touch(sinceLastFrame(view));
        m_stream.endFrame();
        return;
    }

    PROFILE_SCOPE("GLBackend::render");
    PROFILE_GPU_SCOPE("GPU.Frame");

    beginFrame(view, resources);

    // Before the programs' checks and the world's uploads, which these images cover while they take many frames.
    if (view.work) view.work->run(m_imageLane);

    const FrameKind last = m_kind;
    if (!programsReady(view)) {
        m_kind = FrameKind::Compiling;
        drawChrome(view);
        endFrame(view);
        settle(view);
        return;
    }

    // Before the frame's draws, which read what these jobs write.
    if (view.work) view.work->run(m_assetLane);

    // Before the world, which reads the sky's light.
    followSky(view);
    advance(view);
    m_kind = kindOf(view);
    bindShadowAtlas(view);
    m_raises = raises(view);
    if (m_kind == FrameKind::World) {
        drawWorld(worldOf(view), view.objects->visible, GLFrameContext::Draw::Eye, last == FrameKind::World);
    } else if (m_raises) {
        // It goes up undrawn. No shadow is planned, so the sun's layers keep what they show.
        raiseWorld(view);
    }
    // A frame that hid the shown world again would lose what the player sees.
    if (m_kind != FrameKind::Hidden) m_worldDrawn = true;

    m_lent = &view;
    if (view.work) view.work->run(m_lane);
    m_lent = nullptr;
    // Advanced after each lane too, so what the frame's work ended counts in the same frame.
    advance(view);
    runBakes(view);
    advance(view);
    // A world frame drew its chrome with its passes; any other draws it over its work.
    if (m_kind != FrameKind::World) drawChrome(view);
    endFrame(view);
    settle(view);
}

void GLBackend::advance(const RenderView& view) {
    if (!view.arrival || view.arrival->isOver()) return;
    using Stage = ArrivalStages::Stage;
    const RenderSettings& settings = *view.settings;
    const auto open = [&](Stage stage) -> uint64_t {
        switch (stage) {
            case Stage::Uploads:  return m_mirror.queued();
            case Stage::Sky:      return m_sky.due();
            case Stage::StandIns: return m_standIns.roundFor(settings);
            case Stage::Objects:
                // From none: they go up in pieces even where the copies followed this world before.
                m_objects.arrive();
                m_lightmaps.arrive();
                return view.objects->draws.size();
            case Stage::Warming:
                if (view.hasCamera) m_warming.begin(*view.objects);
                return 0;
            case Stage::Captures:
                m_spentDue.reset();
                if (!view.hasCamera) return 0;
                // Here alone, as their making anew in play would fall into a frame that one sees.
                if (!lowestSlotDirectionalCaster(view.lists.lights) || view.objects->fixedCasterCount == 0) m_shadowAtlas.releaseSunLayers(m_spent);
                m_irradianceBaker.arrive();
                m_probes.arrive(view);
                m_lightmapBaker.arrive();
                return 0;
            default:              return 0;
        }
    };
    const auto left = [&](Stage stage, uint64_t mark) -> uint32_t {
        switch (stage) {
            case Stage::Uploads:  return m_mirror.leftUpTo(mark);
            case Stage::Sky:      return m_sky.left(mark);
            case Stage::StandIns: return m_standIns.left(mark, settings);
            // The frame's cull ran for this world if the last frame said it would read it.
            case Stage::Gathered: return m_readsWorld && m_saidOf == view.worldEpoch ? 0u : 1u;
            default:              break;
        }
        // A world with no camera draws nothing, so it has nothing to bring up.
        if (!view.hasCamera && stage != Stage::Captures) return 0;
        switch (stage) {
            case Stage::Objects:  return objectsLeft(*view.objects, mark);
            case Stage::Warming:  return m_warming.left();
            case Stage::Captures: {
                const uint32_t captures = view.hasCamera ? capturesLeft() : 0u;
                if (captures > 0) return captures + m_spent.count();
                // Open till what was let go of by their end is freed too, so the world's first frames free none.
                if (!m_spentDue) m_spentDue = m_spent.added();
                return m_spent.leftUpTo(*m_spentDue);
            }
            default:              return 0;
        }
    };
    view.arrival->advance(Stage::Uploads, Stage::Over, open, left);

    // Asked once a world, as the driver may wait for its own thread to answer.
    if (view.arrival->isOver() && Vkm::OpenGL::ranOutOfMemory()) {
        LOG_ERROR("The graphics card has no memory left for this world: parts of it are missing or black. A lower quality needs less of it");
    }
}

uint32_t GLBackend::objectsLeft(const RenderObjects& objects, uint64_t mark) const {
    // Each region of the stream takes its room in a frame of its own, so play makes none.
    uint32_t lacks = m_stream.sized() ? 0u : 1u;
    for (const GLHeldObjects* copy : {&m_objects.written(), &m_lightmaps.written()}) {
        if (!copy->isCompleteFor(objects)) lacks += static_cast<uint32_t>(mark - std::min<uint64_t>(mark, copy->done()));
    }
    return lacks;
}

bool GLBackend::raises(const RenderView& view) {
    return view.arrival && view.arrival->stage() >= ArrivalStages::Stage::Objects && view.hasCamera;
}

void GLBackend::raiseWorld(const RenderView& view) {
    const ArrivalStages::Stage stage = view.arrival->stage();
    // Only what the stage took goes up in pieces.
    const bool paced = stage == ArrivalStages::Stage::Objects;
    makeStreamRoom(view);
    uploadObjects(worldOf(view), paced);
    m_lightmaps.prepare(*view.objects, m_mirror, m_stream, paced);
    if (stage == ArrivalStages::Stage::Warming) m_warming.follow(*view.objects);
}

void GLBackend::makeStreamRoom(const RenderView& view) {
    const uint64_t bones = view.lists.skinMatrices ? view.lists.skinMatrices->size() : 0;
    const uint64_t bytes = GLObjectBuffer::mostBytes(view.objects->draws.size()) + bones * sizeof(glm::mat4);
    // The bones are one write after the objects' own.
    const uint64_t most = Vkm::OpenGL::StreamRing::roomFor(bytes, 2);
    if (m_stream.fits(most)) return;
    const double room = std::min(most / FILL_MARK, static_cast<double>(Vkm::OpenGL::StreamRing::MOST_REGION_BYTES));
    m_stream.reserve(static_cast<uint32_t>(room));
}

void GLBackend::settle(const RenderView& view) {
    m_standInsOwed = standInsDue(view) ? m_standIns.progress(*view.settings) : RenderReadiness{};
    m_readsWorld   = !view.arrival || view.arrival->stage() >= ArrivalStages::Stage::Gathered;
    m_saidOf       = view.worldEpoch;
}

void GLBackend::beginFrame(const RenderView& view, const ResourceManager& resources) {
    m_times.begin({view.surfaceWidth, view.surfaceHeight});
    m_weather.bindStill();

    m_lightmaps.beginFrame(view.loadingCovers(), m_stream, m_spent);

    // Before anything reads a cache: nothing downstream can tell a cache built from a replaced world.
    onWorldReplaced(view);

    PROFILE_SCOPE("Render/SyncAssets");
    m_mirror.sync(view, resources);
    m_mirror.setTextureAnisotropy(static_cast<float>(view.settings->textureAnisotropy));
}

void GLBackend::endFrame(const RenderView& view) {
    PROFILE_SCOPE("Render/EndFrame");
    // The bakes leave their own target bound; what draws after the frame, such as the editor UI, draws into the window.
    m_window.bind();

    // After the passes, so no copy waits for a draw.
    m_inUse.touch(sinceLastFrame(view));

    // Every command that reads what the frame streamed is issued, so the ring may fence its region.
    m_stream.endFrame();

    // After the stream: the mirror frees what the stream has waited for (GLAssetMirror::endFrame()).
    m_mirror.endFrame();
    m_spent.endFrame();

    PROFILE_GPU_COLLECT();
}

void GLBackend::followSky(const RenderView& view) {
    m_sky.followClouds(*view.environment, view.weather.clouds, view.camera.position, view.sceneHeight(), view.frameSeconds);
    const GLAssetTexture* skyImage = m_mirror.getTexture(view.skyImage);
    const GLTexturePlace place = skyImage ? skyImage->place() : GLTexturePlace{};
    const bool coming = view.skyImage && !skyImage && !m_mirror.textureFailed(view.skyImage);
    m_sky.follow(*view.environment, {place, m_mirror.textureUploadId(view.skyImage), coming});
}

void GLBackend::bindShadowAtlas(const RenderView& view) {
    // Before the shadow plan, so both agree on the tile size.
    PROFILE_SCOPE("Render/ShadowAtlasInit");
    m_shadowAtlas.init(view.settings->shadowResolution);
    // Bound for what draws before a pass binds them, such as a bake's capture: the driver validates every declared shadow sampler at draw time.
    m_shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    m_shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);
}

std::optional<FrameJob::Piece> GLBackend::standInsNext() {
    if (!hidden(*m_lent)) return std::nullopt;
    return m_standIns.next(*m_lent->settings);
}

uint64_t GLBackend::standInsRun(uint64_t most) {
    const size_t laid = m_standIns.slice(*m_lent, most);
    if (laid > 0) drawStandIns();
    m_standIns.drawn();
    return laid;
}

void GLBackend::drawStandIns() {
    const RenderView& standIns = m_standIns.view();
    const WorldSource source{standIns, m_standIns.mirror(), m_standIns.objects(), m_standIns.plan(), m_standIns.lightmaps(), {}};
    drawWorld(source, m_standIns.listed(), GLFrameContext::Draw::StandIns, false);
    // Its water, its light and what lies open there are not the world's. Its snow is drawn a slice after it is worked out.
    m_water.forget();
    m_exposurePass.forget();
    m_shadowPlan.forgetOpenSky();
    if (!m_standIns.underWay()) m_snow.forget();

    const uint8_t bakes = m_standIns.bakes();
    if (bakes == GLStandIns::NO_BAKES) return;
    const GLBakeFrame frame{standIns, m_standIns.mirror(), m_standIns.objects(), m_stream, m_fixedWorld, m_spent, true};
    if (bakes & GLStandIns::LIGHTMAPS) m_lightmapBaker.warm(frame, m_standIns.listed());
    if (bakes & GLStandIns::VOLUME) m_irradianceBaker.warm(frame);
    if (bakes & GLStandIns::PROBE) m_probes.warm();
    if (bakes & GLStandIns::SKY) m_sky.warm();
}

bool GLBackend::isAt(ArrivalStages::Stage stage) const {
    return m_raises && m_lent->arrival->stage() == stage;
}

std::optional<FrameJob::Piece> GLBackend::warmingNext() {
    // A slice draws as a frame of play would, so it waits for the stages before it.
    if (!isAt(ArrivalStages::Stage::Warming) || m_warming.left() == 0) return std::nullopt;
    return FrameJob::Piece{0, 1, true};
}

uint64_t GLBackend::warmingRun(uint64_t most) {
    const RenderView& view = *m_lent;
    const std::vector<uint32_t>& slice = m_warming.slice(*view.objects, most);
    drawWorld(worldOf(view), slice, GLFrameContext::Draw::Warming, false);
    return slice.size();
}

std::optional<FrameJob::Piece> GLBackend::snowNext() {
    // It followed the world that the frame drew.
    return m_kind == FrameKind::World ? m_snow.next() : std::nullopt;
}

uint64_t GLBackend::snowRun(uint64_t most) {
    const uint64_t done = m_snow.run({m_mirror, m_stream, m_objects, m_skinPalette, m_spent}, most);
    passState();
    return done;
}

std::optional<FrameJob::Piece> GLBackend::volumeNext() {
    return m_irradianceBaker.next(*m_bakeFrame);
}

uint64_t GLBackend::volumeRun(uint64_t most) {
    const bool due = volumeDue(m_bakeFrame->covered);
    const uint64_t units = m_irradianceBaker.run(*m_bakeFrame, most);
    // This piece ended the volume's due, which the probes waited for.
    if (due && !volumeDue(m_bakeFrame->covered)) beginProbes(*m_bakeFrame);
    return units;
}

std::optional<FrameJob::Piece> GLBackend::lightmapsNext() {
    return m_lightmapBaker.next(*m_bakeFrame);
}

uint64_t GLBackend::lightmapsRun(uint64_t most) {
    return m_lightmapBaker.run(*m_bakeFrame, most);
}

std::optional<FrameJob::Piece> GLBackend::probesNext() {
    // They capture what the volume lights, so it goes first.
    if (volumeDue(m_bakeFrame->covered)) return std::nullopt;
    return m_probes.next(*m_bakeFrame);
}

uint64_t GLBackend::probesRun(uint64_t most) {
    return m_probes.run(*m_bakeFrame, most);
}

std::optional<FrameJob::Piece> GLBackend::objectsNext() {
    if (!isAt(ArrivalStages::Stage::Objects) || m_objects.written().isComplete()) return std::nullopt;
    return FrameJob::Piece{0, m_objects.written().piece(), true};
}

uint64_t GLBackend::objectsRun(uint64_t) {
    return m_objects.fill(*m_lent->objects, m_stream);
}

std::optional<FrameJob::Piece> GLBackend::columnsNext() {
    if (!m_objects.outgrowing()) return std::nullopt;
    return FrameJob::Piece{0, 1, true};
}

uint64_t GLBackend::columnsRun(uint64_t) {
    m_objects.grow(m_stream);
    return 1;
}

std::optional<FrameJob::Piece> GLBackend::placesNext() {
    if (!isAt(ArrivalStages::Stage::Objects) || m_lightmaps.written().isComplete()) return std::nullopt;
    return FrameJob::Piece{0, m_lightmaps.written().piece(), true};
}

uint64_t GLBackend::placesRun(uint64_t) {
    return m_lightmaps.placeShown(*m_lent->objects, m_mirror, m_stream);
}

bool GLBackend::hidden(const RenderView& view) const {
    if (view.loadingCovers()) return true;
    return view.splashShows() ? !m_checksSlow : !m_worldDrawn;
}

bool GLBackend::standInsDue(const RenderView& view) const {
    // Each program draws first while nothing shows, so the driver finishes it there and not in play.
    return hidden(view) && m_standIns.due(*view.settings);
}

GLBackend::FrameKind GLBackend::kindOf(const RenderView& view) const {
    // A ready world is drawn from the splash's last fade on, so what its first frames make does not show.
    const bool underSplash = view.splashShows() && !view.splash->ending;
    if (view.loadingCovers() || underSplash || standInsDue(view)) return FrameKind::Hidden;
    return view.hasCamera ? FrameKind::World : FrameKind::Blank;
}

GLBackend::WorldSource GLBackend::worldOf(const RenderView& view) {
    return {view, m_mirror, m_objects, m_shadowPlan, m_lightmaps, m_sky.clouds().shown()};
}

void GLBackend::drawWorld(
    const WorldSource& source,
    const std::vector<uint32_t>& listed,
    GLFrameContext::Draw draw,
    bool continues
) {
    const RenderView& view = source.view;
    // Sorted on the pool while the earlier passes draw. The stand-ins draw the alpha particles at half size to warm those programs, so they leave the eye's choice of size alone.
    m_particlePass.prepare(view, draw != GLFrameContext::Draw::StandIns);
    GLTarget& sceneRender = sizeTargets(view);
    // Only a draw reads the bones, so a frame that raises a world and draws it behind the cover writes them once.
    {
        PROFILE_SCOPE("Render/SkinPalette");
        m_skinPalette.update(view.lists.skinMatrices, m_stream);
    }
    // Whatever source drew last, all of this one's missing objects go up now and its places are bound.
    uploadObjects(source, false);
    source.lightmaps.prepare(*view.objects, source.mirror, m_stream, false);
    source.lightmaps.bindObjects();
    planShadows(source);

    partitionDrawables(source, listed);
    uploadFrameBlocks(source);

    // Each pass binds and clears its own target.
    GLFrameContext ctx = frameContext(source, sceneRender);
    ctx.draw = draw;

    {
        PROFILE_SCOPE("Render/OpaqueBatch");
        const BatchSource batch{*view.objects, source.mirror, m_stream, m_skinPalette.count()};
        m_opaqueBatcher.buildGrouped(m_opaque, batch, ctx.meshes());
    }

    // The source's own sky: the scene's, or the stand-ins' where the scene has none.
    const std::optional<SkyParams> sky = m_sky.procedural(*view.environment);
    ctx.sky        = sky ? &*sky : nullptr;
    ctx.clouds     = draw != GLFrameContext::Draw::StandIns ? &m_sky.clouds() : nullptr;
    ctx.continues  = continues;
    // From the Environment's angles, as the key light is (SkySystem), so sky and shadows agree.
    ctx.sunDir     = view.environment->sunDirection();
    ctx.listed     = &listed;
    ctx.exposure   = m_exposurePass.stops(*view.settings, view.frameSeconds);
    // The cull reads every object's world box. Not on a warming slice, whose objects the cull did not all write.
    if (view.settings->occlusionCulling && draw != GLFrameContext::Draw::Warming) {
        PROFILE_SCOPE("Render/OcclusionPrepare");
        if (m_occlusion.prepare(m_opaqueBatcher, *view.objects)) {
            ctx.occlusion = &m_occlusion;
        }
    }

    ctx.scene   = &m_sceneHDR;
    ctx.scratch = &m_scratch;

    // The stand-ins have none.
    ctx.probeCount = draw != GLFrameContext::Draw::StandIns ? m_probes.bind(view) : 0;

    runPasses(ctx, draw == GLFrameContext::Draw::Eye ? PASS_COUNT : PASS_COUNT - CHROME_PASSES);
    // What runs after the passes bakes, and an editor's previews show no weather.
    m_weather.bindStill();
    plotFrame(view, ctx);
}

GLTarget& GLBackend::sizeTargets(const RenderView& view) {
    // The reflection inputs exist while SSR is on.
    const bool reflect = view.settings->ssr;
    m_sceneHDR.resize(view.sceneWidth(), view.sceneHeight(), 1, reflect);

    // The multisampled twin exists only while MSAA is on. What draws where: docs/render/inside.md.
    const uint32_t samples = view.settings->msaaSamples;
    if (samples <= 1) {
        m_sceneMS.release();
        return m_sceneHDR;
    }
    m_sceneMS.resize(view.sceneWidth(), view.sceneHeight(), samples, reflect);
    return m_sceneMS;
}

void GLBackend::planShadows(const WorldSource& source) {
    // First: the plan gives each light the atlas slot the lights SSBO carries (spot.w).
    PROFILE_SCOPE("Shadow/Plan");
    source.plan.build(source.view, source.mirror, m_shadowAtlas.tileResolution(), source.clouds.letSunThrough());
    // Reported once, until the atlas takes a plan again.
    const bool laidOut = m_shadowAtlas.layout(source.plan.tileSizes());
    if (!laidOut && !m_layoutRefusedLogged) {
        LOG_ERROR("Shadow tiles did not fit the atlas; shadows keep last frame's places");
    }
    m_layoutRefusedLogged = !laidOut;
    source.plan.placeTiles(m_shadowAtlas);
    if (!source.plan.seesOpenSky()) m_shadowAtlas.releaseOpenSky(m_spent);
}

void GLBackend::uploadFrameBlocks(const WorldSource& source) {
    PROFILE_SCOPE("Render/FrameUBOs");
    const RenderView& view = source.view;
    const float width  = static_cast<float>(view.sceneWidth());
    const float height = static_cast<float>(view.sceneHeight());
    m_camera.update(view.camera, glm::vec2(width, height));
    const std::vector<LightData>& lights = view.lists.lights;
    const bool forCapture = false;
    m_weather.update(view.weather, source.clouds, view.camera.position, m_snow.knowsGround());
    if (m_snow.knowsGround()) m_snow.bindGround();
    m_sky.clouds().bindCover();
    m_lights.update(lights, source.plan.lightSlots(), forCapture, source.lightmaps.channels(lights));
    source.plan.uploadAndBind();
}

void GLBackend::runPasses(GLFrameContext& ctx, size_t count) {
    // Every pass, and what runs after them, starts from the same state.
    for (size_t i = 0; i < count; ++i) {
        const PassEntry& entry = m_passes[i];
        PROFILE_SCOPE_NAMED(entry.name);
        PROFILE_GPU_SCOPE_NAMED(entry.name);
        passState();
        entry.pass.execute(ctx);
    }
    passState();
}

void GLBackend::plotFrame(const RenderView& view, const GLFrameContext& ctx) const {
    size_t billboards = 0;
    for (const ParticleLists& blend : view.lists.particles) billboards += blend.billboards.size();
    PROFILE_PLOT("Render/Drawables",   static_cast<int64_t>(view.objects->visible.size()));
    PROFILE_PLOT("Render/Opaque",      static_cast<int64_t>(m_opaque.size()));
    PROFILE_PLOT("Render/AlphaMask",   static_cast<int64_t>(m_alphaMask.size()));
    PROFILE_PLOT("Render/Transparent", static_cast<int64_t>(m_transparent.size()));
    PROFILE_PLOT("Render/Lights",      static_cast<int64_t>(view.lists.lights.size()));
    PROFILE_PLOT("Render/SceneMeshes", static_cast<int64_t>(view.objects->scene.size()));
    PROFILE_PLOT("Render/Particles",   static_cast<int64_t>(billboards));
    PROFILE_PLOT("Render/Probes",      static_cast<int64_t>(ctx.probeCount));
    PROFILE_PLOT("Render/SkinBones",   static_cast<int64_t>(m_skinPalette.count()));

    PROFILE_PLOT("Render/Exposure", static_cast<double>(ctx.exposure));
}

void GLBackend::uploadObjects(const WorldSource& source, bool paced) {
    const RenderView& view = source.view;
    // Every object's transform, once: index lists name objects in it.
    PROFILE_SCOPE("Render/Objects");
    // GLSnowGround reads their boxes too.
    const bool boxed = view.settings->occlusionCulling || !view.weather.ground.isBare();
    source.objects.upload(*view.objects, boxed, m_stream, paced);
}

std::optional<FrameJob::Piece> GLBackend::programsNext() {
    if (m_lent->splashShows() && m_checksSlow) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t GLBackend::programsRun(uint64_t) {
    if (Vkm::OpenGL::startNextShader()) return 1;
    const auto begun = std::chrono::steady_clock::now();
    if (!Vkm::OpenGL::checkNextShader()) return 0;
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - begun;
    m_checksSlow = m_checksSlow || took.count() > m_lent->work->share();
    return 1;
}

std::optional<FrameJob::Piece> GLBackend::imagesNext() {
    GLTexturePages& pages = m_mirror.texturePages();
    for (GLNamedImage* image : m_splashPass.images()) {
        m_image = image;
        if (const std::optional<FrameJob::Piece> piece = image->next(pages)) return piece;
    }
    m_image = &m_loadingPass.picture();
    return m_image->next(pages);
}

uint64_t GLBackend::imagesRun(uint64_t most) {
    return m_image->run(m_mirror.texturePages(), most);
}

bool GLBackend::programsReady(const RenderView& view) {
    if (m_programsReady) return true;
    m_lent = &view;
    if (view.work) view.work->run(m_programLane);
    else while (Vkm::OpenGL::startNextShader() || Vkm::OpenGL::checkNextShader()) {}
    m_lent = nullptr;
    const Vkm::OpenGL::ShaderCount count = Vkm::OpenGL::countShaders();
    m_programsReady = count.unchecked == 0;
    return m_programsReady;
}

void GLBackend::drawChrome(const RenderView& view) {
    m_window.bind();
    passState();
    const auto width  = static_cast<int32_t>(view.surfaceWidth);
    const auto height = static_cast<int32_t>(view.surfaceHeight);
    Vkm::OpenGL::setViewport(0, 0, width, height);
    m_window.clearColor(0, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));

    GLFrameContext ctx = frameContext(worldOf(view), m_sceneHDR);
    if (m_kind == FrameKind::Blank) {
        passState();
        m_uiPass.execute(ctx);
    }
    passState();
    m_splashPass.execute(ctx);
    passState();
    m_loadingPass.execute(ctx);
    passState();
}

GLFrameContext GLBackend::frameContext(const WorldSource& source, GLTarget& sceneRender) {
    return GLFrameContext{
        source.view,
        source.mirror,
        m_stream,
        m_spent,
        m_window,
        m_screenTri,
        m_unitCube,
        m_camera,
        m_sceneHDR,
        sceneRender,
        m_shadowAtlas,
        source.plan,
        m_ibl,
        m_sky.atmosphere(),
        m_clusterGrid,
        m_irradiance,
        m_skinPalette,
        source.objects,
        m_water,
        m_snow,
        source.lightmaps,
        m_alphaMask,
        m_transparent,
        m_opaqueBatcher
    };
}

void GLBackend::passState() {
    // vkmOpenGL skips state GL already holds.
    Vkm::OpenGL::setDefaultState(GLDepth::EYE_TEST_EQUAL, GL_NONE);
}

void GLBackend::runBakes(const RenderView& view) {
    // Covered, the bakes wait for their stage; in play, for the world's own sky, which would remake them.
    const bool covered = view.loadingCovers();
    const bool ready   = covered ? raises(view) && view.arrival->stage() == ArrivalStages::Stage::Captures : !m_sky.awaited();
    m_bakes = ready && (covered || m_kind == FrameKind::World);
    if (!m_bakes) return;

    const GLBakeFrame frame{view, m_mirror, m_objects, m_stream, m_fixedWorld, m_spent, covered};
    beginBakes(frame);

    if (view.work) {
        m_bakeFrame = &frame;
        view.work->run(m_bakeLane);
        m_bakeFrame = nullptr;
    }
    // What only a bake draws with is let go of (docs/render/gpu-memory.md). A light needs a second of play to rest, which a covered world's captures do not wait for.
    if (covered ? capturesLeft() == 0 : bakesRest()) {
        m_sceneCapture.release();
        m_volumeShadow.release(m_spent);
        m_probeShadow.release(m_spent);
        m_lightmaps.releaseBaking();
        m_probes.releaseCapture();
    }
}

uint32_t GLBackend::capturesLeft() const {
    return m_irradianceBaker.arrivalLeft() + m_probes.arrivalLeft() + m_lightmapBaker.arrivalLeft();
}

void GLBackend::beginBakes(const GLBakeFrame& frame) {
    PROFILE_SCOPE("Render/Bakes");
    const RenderView& view = frame.view;
    m_fixedWorld.follow(*view.objects, m_mirror);

    // No volume lights the volume.
    m_irradianceBaker.update(frame, captureAmbient(view, nullptr));

    m_lightmapBaker.update(frame);

    if (!volumeDue(frame.covered)) beginProbes(frame);
}

bool GLBackend::volumeDue(bool covered) const {
    if (covered) return m_irradianceBaker.arrivalLeft() > 0;
    const RenderReadiness owed = m_irradianceBaker.progress();
    return owed.done < owed.total;
}

void GLBackend::beginProbes(const GLBakeFrame& frame) {
    const bool lit = frame.view.lists.irradianceVolume && m_irradiance.isReady();
    const GLIrradianceVolume* volume = lit ? &m_irradiance : nullptr;
    m_probes.update(frame, volume, captureAmbient(frame.view, volume));
}

CaptureAmbient GLBackend::captureAmbient(const RenderView& view, const GLIrradianceVolume* volume) const {
    CaptureAmbient ambient;
    ambient.sky          = m_ibl.version();
    ambient.skyReady     = m_ibl.isReady();
    ambient.skyIntensity = view.environment->sky.intensity;
    ambient.volumeLight  = volume ? volume->lightId() : 0u;
    return ambient;
}

void GLBackend::onWorldReplaced(const RenderView& view) {
    if (view.worldEpoch != m_worldEpoch) {
        PROFILE_SCOPE("Render/WorldReplaced");

        m_worldEpoch = view.worldEpoch;
        // The captures wait for the new world's own sky (GLSky::awaited).
        m_sky.arrive();
        m_worldUnseen = true;
        m_exposurePass.forget();        // adapted to the last world's light
        m_snow.forget();
        // The captures' shadow maps show the last world's casters.
        m_volumeShadow.forget();
        m_probeShadow.forget();
        m_warming.forget();
        m_kind = FrameKind::Empty;
        // Reused shadow tiles and sun layers picture the world and its meshes.
        m_shadowAtlas.invalidate();
        m_shadowPlan.invalidate();
        // The new world's objects and lightmap places go up from none, in pieces.
        m_objects.arrive();
        m_lightmaps.arrive();
    }

    // On the first frame with a camera that holds the new world: the same fixed world keeps its bakes.
    if (!m_worldUnseen || !view.hasCamera) return;
    m_worldUnseen = false;
    const uint64_t was = m_fixedWorld.digest(GLFixedWorld::Reads::Looks);
    m_fixedWorld.follow(*view.objects, m_mirror);
    if (m_fixedWorld.digest(GLFixedWorld::Reads::Looks) == was) {
        LOG_INFO("Scene replaced by the same fixed world; its bakes kept");
        return;
    }
    m_probes.invalidate();
    m_irradianceBaker.invalidate();
    m_lightmapBaker.invalidate(m_spent);
    m_lightmaps.clear();
    LOG_INFO("Scene replaced; baked captures of it dropped");
}

void GLBackend::partitionDrawables(const WorldSource& source, const std::vector<uint32_t>& listed) {
    PROFILE_SCOPE("Render/Partition");
    m_opaque.clear();
    m_alphaMask.clear();
    m_transparent.clear();
    const RenderObjects& objects = *source.view.objects;
    m_opaque.reserve(listed.size());
    for (const uint32_t object : listed) {
        if (GLWater::onGrid(objects, object)) continue;
        const GLMaterial* material = source.mirror.getMaterial(objects.draws[object].material);
        const MaterialType type    = material ? material->type() : MaterialType::Opaque;
        if (type == MaterialType::Transparent)    m_transparent.push_back(object);
        else if (type == MaterialType::AlphaMask) m_alphaMask.push_back(object);
        else                                      m_opaque.push_back(object);
    }
}

std::optional<GLBackend::PreviewParts> GLBackend::previewParts() {
    if (!m_programsReady || !m_work) return std::nullopt;
    return PreviewParts{
        m_window,
        m_mirror,
        m_stream,
        m_ibl,
        m_shadowAtlas,
        m_forwardPrograms,
        m_sceneCapture,
        m_cubeConvolver,
        *m_work
    };
}

uint32_t GLBackend::rebuildChangedPrograms(Vkm::OpenGL::ShaderFiles files) {
    // Every Vkm::OpenGL::Shader registers itself, so this reaches all of them.
    const uint32_t rebuilt = Vkm::OpenGL::reloadChangedShaders(std::move(files));
    if (rebuilt > 0) {
        m_shadowAtlas.invalidate();
        m_shadowPlan.invalidate();
        m_snow.forget();
    }
    return rebuilt;
}

uint32_t GLBackend::maxAnisotropy() const {
    return static_cast<uint32_t>(Vkm::OpenGL::maxSupportedAnisotropy());
}

RenderReadiness GLBackend::readiness() const {
    RenderReadiness readiness;
    readiness.splashPending  = m_splashPass.pending();
    readiness.loadingPending = m_loadingPass.pending();
    readiness.uploads        = m_mirror.deferred();
    readiness.readsWorld     = m_readsWorld;
    // What was let go of and is still to free is work under way too.
    readiness.rests          = m_programsReady && m_kind != FrameKind::Empty && !m_sky.awaited() && !m_sky.clouds().areChanging()
        && bakesRest() && m_spent.count() == 0 && m_stream.sized() && !m_snow.next();
    if (!m_programsReady) {
        const Vkm::OpenGL::ShaderCount count = Vkm::OpenGL::countShaders();
        readiness.programs = count.live;
        readiness.compiled = count.live - count.unchecked;
    }
    const auto add = [&readiness](const RenderReadiness& bake) {
        readiness.done  += bake.done;
        readiness.total += bake.total;
    };
    add(m_sky.progress());
    // The stand-ins' first draws, as a frame like the last would draw them.
    add(m_standInsOwed);
    if (m_bakes) {
        add(m_irradianceBaker.progress());
        add(m_probes.progress());
        add(m_lightmapBaker.progress());
    }
    return readiness;
}

bool GLBackend::isUploaded(const TextureHandle& texture, uint64_t version) const {
    return m_mirror.isUploaded(texture, version);
}

bool GLBackend::isUploaded(const MeshHandle& mesh, uint64_t version) const {
    return m_mirror.isUploaded(mesh, version);
}

bool GLBackend::readFrame(const RenderView& view) {
    return m_frameReader.read(view, m_window);
}

bool GLBackend::collectFrame(FramePixels& frame, bool wait) {
    return m_frameReader.collect(frame, wait);
}

} // namespace Vkm::Engine
