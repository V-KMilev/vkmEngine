#include "pass/overlay/gl_loading_pass.h"

#include <algorithm>
#include <cmath>

#include "vkm_opengl/core/context.h"

#include "pass/gl_frame_context.h"
#include "pass/overlay/gl_ui_pass.h"
#include "gl_screen_triangle.h"
#include "convention/gl_bindings.h"
#include "core/frame/loading_bar.h"
#include "ecs/component/ui/ui_canvas.h"
#include "resource/asset/texture_asset.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float LONGEST_FRAME = 0.1f;  ///< The most seconds of a frame the clock and the water catch up on, so a held-up frame does not throw the ripples about.

constexpr float STEPS_A_SECOND = 120.0f;  ///< Water steps a second, whatever the frame rate, so the ripples run alike on any screen.

constexpr int CELLS_HIGH = 360;  ///< The grid's rows; its columns follow the screen's shape, so a cell is square.

constexpr int MOST_COLUMNS = CELLS_HIGH * 8;  ///< The grid's most columns: cells stay square up to a screen eight times as wide as high.
static_assert(MOST_COLUMNS <= static_cast<int>(MAX_TEXTURE_EDGE), "the grid fits any backend");

const glm::vec2 CURRENT{0.035f, 0.008f};  ///< The current, in screen heights a second: slowly across, a little up.

constexpr float FILL_RATE = 5.0f;  ///< The bar's fill eases toward the progress at this rate, a second, so a step does not jump.

int columnsFor(float aspect) {
    const float columns = std::clamp(CELLS_HIGH * aspect, 1.0f, static_cast<float>(MOST_COLUMNS));
    return static_cast<int>(std::lround(columns));
}

} // namespace

GLLoadingPass::GLLoadingPass(GLUIPass& ui)
    : m_ui(ui)
    , m_step("overlay/loading/water/step")
    , m_water("overlay/loading/water")
    , m_bar("overlay/loading/bar")
{}

GLLoadingPass::~GLLoadingPass() = default;

void GLLoadingPass::makeWater(float aspect) {
    const glm::ivec2 cells(columnsFor(aspect), CELLS_HIGH);
    if (cells != m_cells) {
        m_cells = cells;
        const auto across = static_cast<uint32_t>(m_cells.x);
        const auto down   = static_cast<uint32_t>(m_cells.y);
        Vkm::OpenGL::Sampling tiled;
        tiled.wrapS = GL_REPEAT;
        tiled.wrapT = GL_REPEAT;
        for (auto& grid : m_grid) {
            grid = std::make_unique<Vkm::OpenGL::Texture>(
                "loading_water",
                Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_RG32F, across, down},
                tiled
            );
        }
    }
    for (const auto& grid : m_grid) grid->clear(0, GL_RG, GL_FLOAT, nullptr);
    m_current = 0;
    m_owed    = 0.0f;
}

void GLLoadingPass::step(float seconds, const glm::vec4& path, float push) {
    const glm::vec2 drift = CURRENT * static_cast<float>(CELLS_HIGH);
    const int next = 1 - m_current;
    m_step.setUniform1f("u_step", seconds);
    m_step.setUniform2fv("u_drift", drift);
    m_step.setUniform4fv("u_stir", path);
    m_step.setUniform1f("u_push", push);
    m_grid[m_current]->bindSlot(GLBindings::OverlayTextureSlots::LOADING_WATER);
    m_grid[next]->bindImage(0, GL_WRITE_ONLY);
    namespace Groups = GLBindings::ComputeGroups;
    m_step.dispatch(
        Groups::covering(static_cast<uint32_t>(m_cells.x), Groups::IMAGE),
        Groups::covering(static_cast<uint32_t>(m_cells.y), Groups::IMAGE)
    );
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    m_current = next;
}

void GLLoadingPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    const bool shows = view.loadingShows();
    const bool fresh = shows && !m_shown;
    m_shown = shows;
    if (!shows) return;
    const float seconds = fresh ? 0.0f : std::min(view.frameSeconds, LONGEST_FRAME);
    m_time = fresh ? 0.0f : m_time + seconds;
    drawBackdrop(ctx, seconds, fresh);
    m_ui.draw(ctx, view.cover);
    drawBar(ctx, fresh);
}

void GLLoadingPass::drawBackdrop(GLFrameContext& ctx, float seconds, bool fresh) {
    const RenderView& view = ctx.view;
    // Over the viewport, as the line and the bar are.
    bindBackbufferViewport(ctx);
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const float width  = static_cast<float>(std::max(view.viewportWidth, 1u));
    const float height = static_cast<float>(std::max(view.viewportHeight, 1u));
    const float aspect = width / height;
    if (fresh || m_cells.x != columnsFor(aspect)) {
        makeWater(aspect);
        m_pointer        = glm::vec2(-1.0f);
        m_pointerSeconds = 0.0f;
    }

    // Whole steps only.
    m_owed += seconds;
    const int steps = static_cast<int>(m_owed * STEPS_A_SECOND);
    m_owed -= static_cast<float>(steps) / STEPS_A_SECOND;

    // The pointer's path in cells since a step last took it, shared out over the steps; the faster it moved, the harder it pushes.
    const glm::vec2 corner(static_cast<float>(view.viewportX), static_cast<float>(view.viewportY));
    const glm::vec2 local = view.pointer - corner;
    const bool over = local.x >= 0.0f && local.y >= 0.0f && local.x < width && local.y < height;
    const glm::vec2 cell = glm::vec2(local.x / width, 1.0f - local.y / height) * glm::vec2(m_cells);
    const glm::vec2 here = over ? cell : glm::vec2(-1.0f);
    m_pointerSeconds += seconds;
    const bool moved     = over && m_pointer.x >= 0.0f && m_pointerSeconds > 0.0f;
    const float push     = moved ? glm::distance(m_pointer, here) / m_pointerSeconds : 0.0f;
    const glm::vec2 from = m_pointer;
    if (steps > 0 || !over) {
        m_pointer        = here;
        m_pointerSeconds = 0.0f;
    }
    for (int i = 0; i < steps; ++i) {
        glm::vec4 path(-1.0f);
        if (moved) {
            const glm::vec2 a = glm::mix(from, here, static_cast<float>(i) / static_cast<float>(steps));
            const glm::vec2 b = glm::mix(from, here, static_cast<float>(i + 1) / static_cast<float>(steps));
            path = glm::vec4(a, b);
        }
        step(1.0f / STEPS_A_SECOND, path, push);
    }

    m_grid[m_current]->bindSlot(GLBindings::OverlayTextureSlots::LOADING_WATER);
    const glm::vec2 flow = CURRENT * m_time;
    m_water.bind();
    m_water.setUniform1f("u_opacity", view.loading->opacity);
    m_water.setUniform1f("u_aspect", aspect);
    m_water.setUniform1f("u_time", m_time);
    m_water.setUniform2fv("u_flow", flow);
    ctx.screenTri.draw();
}

void GLLoadingPass::drawBar(GLFrameContext& ctx, bool fresh) {
    const RenderView& view = ctx.view;

    // Eased toward the progress, never past it; a new load's smaller progress starts it again.
    const float progress = std::clamp(view.loading->progress, 0.0f, 1.0f);
    if (fresh || progress < m_fill) m_fill = progress;
    m_fill += (progress - m_fill) * (1.0f - std::exp(-FILL_RATE * view.frameSeconds));

    const float width  = static_cast<float>(std::max(view.viewportWidth, 1u));
    const float height = static_cast<float>(std::max(view.viewportHeight, 1u));
    const LoadingBarRect bar = loadingBar(width, height);

    bindBackbufferViewport(ctx);
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // The line leaves its command's clip on.
    Vkm::OpenGL::setScissorTest(false);
    m_bar.bind();
    m_bar.setUniform1f("u_opacity", view.loading->opacity * view.loading->content);
    m_bar.setUniform1f("u_time", m_time);
    m_bar.setUniform2f("u_size", width, height);
    m_bar.setUniform4f(
        "u_bar",
        bar.x + 0.5f * bar.width,
        height - (bar.y + 0.5f * bar.height),
        0.5f * bar.width,
        0.5f * bar.height
    );
    m_bar.setUniform1f("u_fill", m_fill);
    m_bar.setUniform1f("u_scale", height / UICanvas::REFERENCE_HEIGHT);
    ctx.screenTri.draw();
}

} // namespace Vkm::Engine
