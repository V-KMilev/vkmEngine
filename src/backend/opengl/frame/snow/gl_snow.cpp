#include "frame/snow/gl_snow.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include <glm/common.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "core/frame/weather/weather_data.h"
#include "gl_profiler.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float THIN  = 0.01f;   // Snow under this depth is painted alone, in meters.
constexpr float WHOLE = 0.02f;   // From this depth on nothing of what is painted shows through the surface, in meters.
constexpr float STEP  = 0.002f;  // The map follows the depth in steps of this, in meters.
constexpr float COVER = 0.80f;   // From this share of whitened ground on, what lies on it begins to have a depth.

constexpr uint32_t PAIR = 2;  // A ring moves on by so many of its cells at once, so that it begins on a corner of the one round it.

constexpr float REACH = GLSnow::TEXEL * static_cast<float>((GLSnow::CELLS / 2 + GLSnow::MARGIN + PAIR) << (GLSnow::RINGS - 1));  // Of the rings to each side of the eye, in meters.
constexpr float LOOKS = 1.0f;  // How far past a corner the ground is looked at, in meters.
static_assert(REACH + LOOKS <= GLSnowGround::REACH, "the ground is known as far as the snow lies on it");

constexpr uint32_t CORNERS = GLSnow::CELLS + 1;  // Along each side of a ring.
constexpr uint32_t KNOTS   = GLSnow::RINGS * 2 * CORNERS * CORNERS;
constexpr uint32_t BLOCKS  = GLSnow::RINGS * (GLSnow::CELLS / GLSnow::BLOCK) * (GLSnow::CELLS / GLSnow::BLOCK);
static_assert(GLSnow::CELLS <= 128 && GLSnow::RINGS <= 4, "a listed surface has 7 bits for each side of its cell and 2 for its ring (snow_drawn.glsl)");
static_assert(9 * GLSnow::LAYERS <= 32, "a cell has 8 bits for the corners of each surface and 1 for its rim (snow_cells.glsl)");

// In std430, of a SnowKnot and a SnowBlock.
constexpr uint32_t KNOT_BYTES  = 44;
constexpr uint32_t BLOCK_BYTES = 8 + 4 * GLSnow::BLOCK * GLSnow::BLOCK;

// The draw of the cells that are drawn whole, and that of those cut finely, whose vertices come after. Neither has an instance yet.
constexpr uint32_t WHOLE_INDICES  = 6;
constexpr uint32_t WHOLE_VERTICES = 4;
constexpr Vkm::OpenGL::DrawElementsIndirectCommand DRAWS[2] = {
    {WHOLE_INDICES, 0, 0, 0, 0},
    {WHOLE_INDICES * GLSnow::FINE * GLSnow::FINE, 0, WHOLE_INDICES, 0, 0}
};

// Adds the indices of a cell that is cut in @p parts along each side, whose first vertex is @p first.
void addCell(uint32_t parts, uint32_t first, std::vector<uint32_t>& corners) {
    const uint32_t side = parts + 1;
    for (uint32_t part = 0; part < parts * parts; ++part) {
        const uint32_t at = first + part / parts * side + part % parts;
        corners.insert(corners.end(), {at, at + side, at + side + 1, at, at + side + 1, at + 1});
    }
}

float depthOf(const WeatherGround& ground) {
    return ground.deep * glm::smoothstep(COVER, 1.0f, ground.snow);
}

} // namespace

GLSnow::GLSnow()
    : m_raise("scene/weather/snow/heights")
    , m_tie("scene/weather/snow/knots")
    , m_layOut("scene/weather/snow/cells")
    , m_look("scene/weather/snow/look")
{
    MaterialUBO data;
    data.albedo           = glm::vec4(1.0f);
    data.attenuationColor = glm::vec4(1.0f);
    data.uvTransform      = glm::vec4(1.0f, 1.0f, 0.0f, 0.0f);
    data.roughness        = 1.0f;
    data.ior              = 1.31f;  // Of ice.
    data.ao               = 1.0f;
    data.normalScale      = 1.0f;
    m_material.send(data);
}

GLSnow::~GLSnow() = default;

void GLSnow::follow(const RenderView& view, const SnowDrawing& drawing, bool whole) {
    m_knows = !view.weather.ground.isBare();
    if (!m_knows) {
        forget();
        m_ground.release(drawing.spent);
        drawing.spent.retire(m_heights);
        for (Vkm::OpenGL::Buffer* buffer : {&m_knots, &m_blocks, &m_drawn, &m_corners}) *buffer = {};
        m_tracks.release(drawing.spent);
        return;
    }
    m_ground.follow(view, drawing, whole);
    m_anew = m_anew || m_ground.drewNear(REACH + LOOKS);
    const float fell = depthOf(view.weather.ground);
    if (fell < THIN) {
        m_deep = 0.0f;
        m_tracks.forget();
        return;
    }
    m_shows = std::min((fell - THIN) / (WHOLE - THIN), 1.0f);
    // In whole steps, so that a slow change does not work the map out every frame.
    const float deep = STEP * std::round(fell / STEP);
    makeSurface();
    const glm::vec3& at = view.camera.position;
    const glm::ivec2 eye = glm::ivec2(glm::floor(glm::vec2(at.x, at.z) / TEXEL));
    const bool waters = m_waters.follow(view, REACH);
    const bool anew   = std::exchange(m_anew, false) || waters || deep != m_deep;
    if (anew || eye != m_eye) work(view, drawing, eye, deep, anew);
    m_tracks.press(view, drawing, m_ground, *m_heights, m_eye);
}

std::optional<FrameJob::Piece> GLSnow::next() const {
    if (!m_knows || m_ground.stale() == 0) return std::nullopt;
    return FrameJob::Piece{0, 1, true};
}

uint64_t GLSnow::run(const SnowDrawing& drawing, uint64_t most) {
    const uint32_t done = m_ground.draw(drawing, static_cast<uint32_t>(std::min<uint64_t>(most, m_ground.stale())));
    m_anew = m_anew || m_ground.drewNear(REACH + LOOKS);
    return done;
}

void GLSnow::forget() {
    m_knows = false;
    m_deep  = 0.0f;
    m_ground.forget();
    m_tracks.forget();
}

void GLSnow::makeSurface() {
    if (m_heights) return;
    m_heights = std::make_unique<Vkm::OpenGL::Texture>(
        "snow_heights",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D_ARRAY, GL_RGBA32F, MAP_RES, MAP_RES, 2 * RINGS}
    );
    m_knots  = Vkm::OpenGL::Buffer("snow_knots", KNOTS * KNOT_BYTES, nullptr, 0);
    m_blocks = Vkm::OpenGL::Buffer("snow_blocks", BLOCKS * BLOCK_BYTES, nullptr, 0);
    m_drawn  = Vkm::OpenGL::Buffer("snow_drawn", sizeof(DRAWS) + SURFACES * sizeof(uint32_t));
    std::vector<uint32_t> corners;
    addCell(1, 0, corners);
    addCell(FINE, WHOLE_VERTICES, corners);
    m_corners = Vkm::OpenGL::Buffer("snow_corners", static_cast<uint32_t>(corners.size() * sizeof(uint32_t)), corners.data(), 0);
    m_vao.setIndexBuffer(m_corners);
}

void GLSnow::work(const RenderView& view, const SnowDrawing& drawing, const glm::ivec2& eye, float deep, bool anew) {
    PROFILE_GPU_SCOPE("Snow");
    const glm::ivec2 last = std::exchange(m_eye, eye);
    m_deep = deep;
    m_ground.bind();
    m_heights->bindImage(0, GL_WRITE_ONLY);
    m_raise.setUniform1f("u_deep", deep);
    m_waters.tell(m_raise, drawing.stream);
    const auto moved = [&](uint32_t ring) { return anew || firstCell(ring, eye) != firstCell(ring, last); };
    for (uint32_t ring = 0; ring < RINGS; ++ring) {
        if (!moved(ring)) continue;
        m_raise.setUniform1i("u_ring", static_cast<int32_t>(ring));
        m_raise.setUniform2iv("u_first", firstCell(ring, eye) - (static_cast<int>(MARGIN) << ring));
        constexpr uint32_t GROUPS = MAP_RES / GLBindings::ComputeGroups::IMAGE;
        static_assert(GROUPS * GLBindings::ComputeGroups::IMAGE == MAP_RES);
        m_raise.dispatch(GROUPS, GROUPS);
    }
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

    m_heights->bindSlot(GLBindings::WeatherTextureSlots::SNOW);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_KNOTS, m_knots.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_BLOCKS, m_blocks.span());
    tellRings(m_tie, eye);
    // From the outermost in, as each takes on the heights of the next at its border.
    for (uint32_t ring = RINGS; ring-- > 0;) {
        if (!moved(ring)) continue;
        m_tie.setUniform1i("u_ring", static_cast<int32_t>(ring));
        const uint32_t groups = GLBindings::ComputeGroups::covering(CORNERS, GLBindings::ComputeGroups::IMAGE);
        m_tie.dispatch(groups, groups);
        Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    }
    tellRings(m_layOut, eye);
    for (uint32_t ring = 0; ring < RINGS; ++ring) {
        // The ring inside it moved with it or alone, and either changes which of its cells are drawn.
        if (!moved(ring) && !(ring > 0 && moved(ring - 1))) continue;
        m_layOut.setUniform1i("u_ring", static_cast<int32_t>(ring));
        m_layOut.dispatch(CELLS / BLOCK, CELLS / BLOCK);
    }
    Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
}

void GLSnow::tellRings(Vkm::OpenGL::ShaderBase& program, const glm::ivec2& eye) {
    glm::mat4 firsts(0.0f);
    static_assert(RINGS == 4);
    for (uint32_t ring = 0; ring < RINGS; ++ring) firsts[static_cast<int>(ring)] = glm::vec4(firstCell(ring, eye), 0.0f, 0.0f);
    program.setUniformMatrix4fv("u_snowFirsts", firsts);
}

glm::ivec2 GLSnow::firstCell(uint32_t ring, const glm::ivec2& eye) {
    const int cell = 1 << ring;
    const int step = static_cast<int>(PAIR) * cell;
    const glm::ivec2 middle = glm::ivec2(glm::floor(glm::vec2(eye) / static_cast<float>(step))) * step;
    return middle - static_cast<int>(CELLS / 2) * cell;
}

void GLSnow::look() {
    PROFILE_GPU_SCOPE("Snow/Look");
    // Counted into by the GPU, so not streamed.
    m_drawn.update(DRAWS, sizeof(DRAWS));
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_BLOCKS, m_blocks.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_DRAWN, m_drawn.span());
    m_tracks.bind(m_look);
    tellRings(m_look, m_eye);
    m_look.dispatch(CELLS / BLOCK, CELLS / BLOCK, RINGS);
    Vkm::OpenGL::memoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
}

void GLSnow::draw(Vkm::OpenGL::Shader& program) const {
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_KNOTS, m_knots.span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_DRAWN, m_drawn.span());
    m_tracks.bind(program);
    tellRings(program, m_eye);
    m_material.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::MATERIAL);
    Vkm::OpenGL::setFaceCulling(true);
    program.setUniform1i("u_snow", 1);
    program.setUniform1f("u_snowShows", m_shows);
    m_vao.multiDrawElementsIndirect(GL_TRIANGLES, m_drawn.span(0, sizeof(DRAWS)));
    // A run drawn next with this program draws its mesh.
    program.setUniform1i("u_snow", 0);
}

} // namespace Vkm::Engine
