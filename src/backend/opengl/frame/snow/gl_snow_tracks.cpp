#include "frame/snow/gl_snow_tracks.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <glm/common.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "core/frame/render_objects.h"
#include "core/frame/weather/weather_data.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_skin_palette.h"
#include "frame/snow/gl_snow.h"
#include "frame/snow/gl_snow_ground.h"
#include "gl_profiler.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr int EDGE = static_cast<int>(GLSnowTracks::RES);
constexpr int STEP = 32;  // The window moves by so many texels at once.

constexpr double FALLS = 60.0;  // The seconds in which the hardest snowfall fills a track,
constexpr double BLOWS = 40.0;  // and a gale that blows loose snow over it.

constexpr double YIELDS = 0.08;  // The seconds in which it gives way under a foot e times as far as it has.

constexpr double LONGEST = 1.0;  // A frame lasts no longer, in seconds.

int wrapped(int texel) {
    return ((texel % EDGE) + EDGE) % EDGE;
}

} // namespace

GLSnowTracks::GLSnowTracks()
    : m_programs{
        Vkm::OpenGL::Shader("scene/weather/tracks"),
        Vkm::OpenGL::Shader("scene/weather/tracks", {"SKINNED"})
    }
{}

GLSnowTracks::~GLSnowTracks() = default;

void GLSnowTracks::press(const RenderView& view, const SnowDrawing& drawing, const GLSnowGround& ground, const Vkm::OpenGL::Texture& snow, const glm::ivec2& eye) {
    PROFILE_GPU_SCOPE("SnowTracks");
    make("snow_tracks", GL_DEPTH_COMPONENT24, m_map, m_target);
    make("snow_tracks_at", GL_R32F, m_at, m_target);
    // A leap of the clock is no time that passed here.
    const double passed  = view.worldSeconds - std::exchange(m_seconds, view.worldSeconds);
    const double seconds = passed > 0.0 && passed < LONGEST ? passed : 0.0;
    fill(view.weather, seconds);
    const glm::vec3& at = view.camera.position;
    const glm::ivec2 middle = STEP * glm::ivec2(glm::floor(glm::vec2(at.x, at.z) / (TEXEL * static_cast<float>(STEP))));
    moveTo(middle - EDGE / 2);
    // In a world that stands still, what moves is placed by hand.
    if (seconds <= 0.0) return;

    snow.bindSlot(GLBindings::WeatherTextureSlots::SNOW);
    drawing.skinPalette.bind();
    for (Vkm::OpenGL::Shader& program : m_programs) {
        program.bind();
        program.setUniform1f("u_tracksFilled", static_cast<float>(m_filled));
        GLSnow::tellRings(program, eye);
    }
    m_programs[1].setUniform1f("u_yields", static_cast<float>(std::exp(seconds / YIELDS) - 1.0));
    gatherGone(drawing, ground);
    if (!m_runs.empty()) {
        const auto bytes = static_cast<uint32_t>(m_stood.size() * sizeof(glm::mat4));
        Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::INSTANCE_MODELS, drawing.stream.write(m_stood.data(), bytes));
        drawListed(drawing);
    }
    gather(view, drawing, ground);
    if (m_runs.empty()) return;
    drawing.objects.bind();
    drawListed(drawing);
}

void GLSnowTracks::drawListed(const SnowDrawing& drawing) {
    if (m_runs.back().posed) make("snow_tracks_before", GL_DEPTH_COMPONENT24, m_before, m_beforeTarget);
    m_list.upload(drawing.stream);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GL_GREATER);
    Vkm::OpenGL::setViewport(0, 0, RES, RES);
    // The window lies over up to four copies of the map, and shows a part of each.
    const glm::ivec2 last = m_from + EDGE - glm::ivec2(wrapped(m_from.x), wrapped(m_from.y));
    for (const int x : {EDGE, 0}) {
        for (const int y : {EDGE, 0}) drawInto(last - glm::ivec2(x, y));
    }
    Vkm::OpenGL::setScissorTest(false);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST_EQUAL);
}

void GLSnowTracks::drawInto(const glm::ivec2& copy) {
    const glm::ivec2 from = glm::max(m_from, copy) - copy;
    const glm::ivec2 to   = glm::min(m_from, copy) + EDGE - copy;
    if (from.x >= to.x || from.y >= to.y) return;
    if (m_runs.back().posed) copyBefore(copy, from, to);
    m_target.bind();
    Vkm::OpenGL::setScissor(from.x, from.y, static_cast<uint32_t>(to.x - from.x), static_cast<uint32_t>(to.y - from.y));
    Vkm::OpenGL::setScissorTest(true);
    for (const Run& run : m_runs) {
        Vkm::OpenGL::Shader& program = m_programs[run.posed ? 1 : 0];
        program.bind();
        program.setUniform2fv("u_corner", TEXEL * glm::vec2(copy));
        m_list.draw(*run.mesh, run.first, run.count);
    }
}

void GLSnowTracks::copyBefore(const glm::ivec2& copy, const glm::ivec2& from, const glm::ivec2& to) {
    const glm::ivec2 least = glm::max(from, glm::ivec2(glm::floor(glm::vec2(m_posed.x, m_posed.y) / TEXEL)) - copy);
    const glm::ivec2 most  = glm::min(to, glm::ivec2(glm::ceil(glm::vec2(m_posed.z, m_posed.w) / TEXEL)) - copy);
    if (least.x >= most.x || least.y >= most.y) return;
    Vkm::OpenGL::setScissorTest(false);
    Vkm::OpenGL::FrameBuffer::blit(m_target, m_beforeTarget, least.x, least.y, most.x, most.y, least.x, least.y, most.x, most.y, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    m_before->bindSlot(GLBindings::WeatherTextureSlots::TRACKS);
}

void GLSnowTracks::release(GLSpentTextures& spent) {
    forget();
    spent.retire(m_map);
    spent.retire(m_at);
    spent.retire(m_before);
}

void GLSnowTracks::bind(Vkm::OpenGL::ShaderBase& program) const {
    if (!m_map) return;
    m_map->bindSlot(GLBindings::WeatherTextureSlots::TRACKS);
    m_at->bindSlot(GLBindings::WeatherTextureSlots::TRACKS_AT);
    program.setUniform1f("u_tracksFilled", m_empty ? static_cast<float>(LASTS) : static_cast<float>(m_filled));
    program.setUniform2iv("u_tracksFrom", m_from);
}

void GLSnowTracks::make(const char* name, GLenum format, std::unique_ptr<Vkm::OpenGL::Texture>& map, Vkm::OpenGL::FrameBuffer& target) {
    if (map) return;
    Vkm::OpenGL::Sampling sampling;
    sampling.wrapS = GL_REPEAT;
    sampling.wrapT = GL_REPEAT;
    map = std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, format, RES, RES},
        sampling
    );
    const bool colors = format != GL_DEPTH_COMPONENT24;
    target.attach(colors ? GL_COLOR_ATTACHMENT0 : GL_DEPTH_ATTACHMENT, *map);
    target.setDrawBuffer(colors ? GL_COLOR_ATTACHMENT0 : GL_NONE);
    target.setReadBuffer(GL_NONE);
}

void GLSnowTracks::fill(const WeatherData& weather, double seconds) {
    m_filled += seconds * (static_cast<double>(weather.now.snow) / FALLS + static_cast<double>(weather.wind.strength()) / BLOWS);
    if (m_filled > static_cast<double>(LASTS - 2)) m_empty = true;
}

void GLSnowTracks::moveTo(const glm::ivec2& from) {
    const glm::ivec2 last = std::exchange(m_from, from);
    const glm::ivec2 off  = glm::abs(from - last);
    if (std::exchange(m_empty, false) || off.x >= EDGE || off.y >= EDGE) {
        m_filled = 0.0;
        empty(from, from + EDGE);
        return;
    }
    if (from.x > last.x) empty({last.x + EDGE, from.y}, from + EDGE);
    if (from.x < last.x) empty(from, {last.x, from.y + EDGE});
    if (from.y > last.y) empty({from.x, last.y + EDGE}, from + EDGE);
    if (from.y < last.y) empty(from, {from.x + EDGE, last.y});
}

void GLSnowTracks::empty(const glm::ivec2& from, const glm::ivec2& to) {
    m_target.bind();
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setScissorTest(true);
    for (int y = from.y; y < to.y;) {
        const int foot = wrapped(y);
        const int tall = std::min(to.y - y, EDGE - foot);
        for (int x = from.x; x < to.x;) {
            const int left = wrapped(x);
            const int wide = std::min(to.x - x, EDGE - left);
            Vkm::OpenGL::setScissor(left, foot, static_cast<uint32_t>(wide), static_cast<uint32_t>(tall));
            m_target.clearDepth(0.0f);
            x += wide;
        }
        y += tall;
    }
    Vkm::OpenGL::setScissorTest(false);
}

void GLSnowTracks::add(const GLMesh& mesh, bool posed, uint32_t matrix) {
    const uint32_t command = static_cast<uint32_t>(m_list.commands().size());
    if (m_runs.empty() || m_runs.back().posed != posed || m_runs.back().mesh->page() != mesh.page()) m_runs.push_back({&mesh, posed, command, 0});
    m_list.commands().push_back(mesh.command(1, static_cast<uint32_t>(m_list.instances().size())));
    m_list.instances().push_back(matrix);
    ++m_runs.back().count;
}

void GLSnowTracks::gather(const RenderView& view, const SnowDrawing& drawing, const GLSnowGround& ground) {
    m_list.clear();
    m_runs.clear();
    m_posed = glm::vec4(glm::vec2(std::numeric_limits<float>::max()), glm::vec2(std::numeric_limits<float>::lowest()));
    const RenderObjects& objects = *view.objects;
    const glm::vec2 from = TEXEL * glm::vec2(m_from);
    const glm::vec2 to   = TEXEL * glm::vec2(m_from + EDGE);
    for (const bool posed : {false, true}) {
        for (uint32_t i = objects.fixedCasterCount; i < objects.casterCount; ++i) {
            const uint32_t object  = objects.scene[i];
            const ObjectDraw& draw = objects.draws[object];
            const Math::AABB& box  = objects.bounds[object];
            if (draw.water != 0 || ground.isGround(object) || box.max.x < from.x || box.min.x > to.x || box.max.z < from.y || box.min.z > to.y) continue;
            const GLMesh* mesh = drawing.mirror.getMesh(draw.mesh);
            if (!mesh || posed != (draw.skinCount > 0 && drawing.skinPalette.count() > 0 && mesh->isSkinned())) continue;
            add(*mesh, posed, object);
            if (posed) m_posed = glm::vec4(glm::min(glm::vec2(m_posed), glm::vec2(box.min.x, box.min.z)), glm::max(glm::vec2(m_posed.z, m_posed.w), glm::vec2(box.max.x, box.max.z)));
        }
    }
}

void GLSnowTracks::gatherGone(const SnowDrawing& drawing, const GLSnowGround& ground) {
    m_list.clear();
    m_runs.clear();
    m_stood.clear();
    for (const GLSnowGround::Gone& gone : ground.gone()) {
        const GLMesh* mesh = drawing.mirror.getMesh(gone.mesh);
        if (!mesh) continue;
        add(*mesh, false, static_cast<uint32_t>(m_stood.size()));
        m_stood.push_back(gone.stood);
    }
}

} // namespace Vkm::Engine
