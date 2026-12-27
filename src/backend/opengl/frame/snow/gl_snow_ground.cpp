#include "frame/snow/gl_snow_ground.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

#include <glm/common.hpp>
#include <glm/vector_relational.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "core/frame/render_objects.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_caster_look.h"
#include "gl_profiler.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

using Ground = GLSnowGround;

constexpr int      SIDE  = static_cast<int>(Ground::TILES);
constexpr uint32_t DRAWN = Ground::TILE + 2 * Ground::BLOWN;  // The edge of what a tile is drawn into, in texels.

constexpr float TILE_SIZE = Ground::TEXEL * static_cast<float>(Ground::TILE);   // In meters.
constexpr float LOOKS_FAR = Ground::TEXEL * static_cast<float>(Ground::BLOWN);  // How far past its edge a tile looks, in meters.

constexpr double RESTS    = 2.0;     // From when on something stands still, in seconds.
constexpr float  STIRS    = 0.002f;  // How far a thing at rest may tremble, in meters.
constexpr float  MOVES_ON = 0.2f;    // And how far one may settle that carries its snow still.

constexpr uint32_t AROUND = 9;  // The tiles round the eye, which are drawn at once where it leapt to.

constexpr float LEVEL_ERROR = 0.01f;  // How far off the copy of a mesh may be that a tile is drawn from, in meters.

int wrapped(int tile) {
    return ((tile % SIDE) + SIDE) % SIDE;
}

bool isApart(const glm::mat4& from, const glm::mat4& to, float by) {
    for (int column = 0; column < 4; ++column) {
        if (glm::any(glm::greaterThan(glm::abs(to[column] - from[column]), glm::vec4(by)))) return true;
    }
    return false;
}

// The first tile and the one past the last that @p box, and what looks at it, touches.
std::pair<glm::ivec2, glm::ivec2> tilesOf(const Math::AABB& box) {
    const glm::vec2 from = (glm::vec2(box.min.x, box.min.z) - LOOKS_FAR) / TILE_SIZE;
    const glm::vec2 to   = (glm::vec2(box.max.x, box.max.z) + LOOKS_FAR) / TILE_SIZE;
    return {glm::ivec2(glm::floor(from)), glm::ivec2(glm::floor(to)) + 1};
}

} // namespace

GLSnowGround::GLSnowGround()
    : m_programs{
        Vkm::OpenGL::Shader("scene/weather/snow/tile"),
        Vkm::OpenGL::Shader("scene/weather/snow/tile", {"UNDER_LEVEL"}),
        Vkm::OpenGL::Shader("scene/weather/snow/tile", {"OVER_GROUND"})
    }
    , m_level("scene/weather/snow/level")
    , m_keep("scene/weather/snow/keep")
{}

GLSnowGround::~GLSnowGround() = default;

void GLSnowGround::follow(const RenderView& view, const SnowDrawing& drawing, bool whole) {
    m_gone.clear();
    m_turn.clear();
    m_eye = view.camera.position;
    const double passed = view.worldSeconds - std::exchange(m_seconds, view.worldSeconds);
    const bool leapt = moveToEye();
    followObjects({*view.objects, drawing.mirror, view.worldSeconds, passed == 0.0 || !m_serial});
    if (whole || leapt) draw(drawing, whole ? stale() : AROUND);
    // Nothing is pressed while the world stands still, so what is gone waits.
    if (passed <= 0.0) return;
    const auto left = std::partition(m_leaving.begin(), m_leaving.end(), [&](const Gone& gone) { return !isFresh(gone.box); });
    m_gone.assign(std::make_move_iterator(left), std::make_move_iterator(m_leaving.end()));
    m_leaving.erase(left, m_leaving.end());
}

uint32_t GLSnowGround::stale() const {
    return static_cast<uint32_t>(std::count_if(m_tiles.begin(), m_tiles.end(), [](const Tile& tile) { return tile.stale; }));
}

uint32_t GLSnowGround::draw(const SnowDrawing& drawing, uint32_t most) {
    PROFILE_GPU_SCOPE("SnowGround");
    pickTiles(most);
    if (m_turn.empty()) return 0;
    makeTargets();
    gather(drawing);
    m_list.upload(drawing.stream);
    drawing.objects.bind();
    for (size_t turn = 0; turn < m_turn.size(); ++turn) drawTile(turn);
    Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST_EQUAL);
    return static_cast<uint32_t>(m_turn.size());
}

void GLSnowGround::forget() {
    m_empty = true;
    m_serial.reset();
    m_stood.clear();
    m_moving.clear();
    m_leaving.clear();
    m_gone.clear();
}

void GLSnowGround::release(GLSpentTextures& spent) {
    forget();
    m_map = {};
    spent.retire(m_depth);
    for (auto& texture : m_drawn) spent.retire(texture);
    for (auto& texture : m_levels) spent.retire(texture);
}

void GLSnowGround::bind() const {
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::SNOW_GROUND, m_map.span());
}

bool GLSnowGround::isGround(uint32_t object) const {
    if (object >= m_stood.size() || m_stood[object].state == State::Away) return false;
    return m_stood[object].state == State::Stands || !isFresh(m_stood[object].box);
}

bool GLSnowGround::drewNear(float reach) const {
    return std::any_of(m_turn.begin(), m_turn.end(), [&](const glm::ivec2& tile) {
        const glm::vec2 off = glm::abs(TILE_SIZE * (glm::vec2(tile) + 0.5f) - glm::vec2(m_eye.x, m_eye.z));
        return std::max(off.x, off.y) < reach + 0.5f * TILE_SIZE;
    });
}

void GLSnowGround::followObjects(const Moment& now) {
    const RenderObjects& objects = now.objects;
    const bool follows = m_serial && (objects.serial == *m_serial || objects.followsOn(*m_serial));
    const bool copies = now.mirror.castersRevision() != std::exchange(m_castersRevision, now.mirror.castersRevision());
    m_serial = objects.serial;
    // What is gone from the end is in no list: the count alone tells.
    if (!follows || copies || !objects.changed.empty() || objects.draws.size() != m_stood.size()) {
        renumber(now, follows);
        m_listed.assign(objects.draws.size(), Listed::No);
        for (size_t i = 0; i < objects.scene.size(); ++i) m_listed[objects.scene[i]] = i < objects.casterCount ? Listed::Casts : Listed::Shadowless;
        if (!follows || copies) {
            for (uint32_t object = 0; object < m_stood.size(); ++object) note(now, object);
        } else {
            for (const uint32_t object : objects.changed) note(now, object);
        }
    }

    const auto rests = [&](uint32_t object) {
        Stood& stood = m_stood[object];
        if (stood.state != State::Moves) return true;
        // A clock that was set back has seen nothing move.
        if (now.seconds >= stood.since && now.seconds - stood.since < RESTS) return false;
        stood.state = State::Stands;
        markStale(stood.box);
        return true;
    };
    m_moving.erase(std::remove_if(m_moving.begin(), m_moving.end(), rests), m_moving.end());
}

void GLSnowGround::renumber(const Moment& now, bool follows) {
    const RenderObjects& objects = now.objects;
    const auto count = static_cast<uint32_t>(objects.draws.size());
    std::unordered_map<uint64_t, Stood> known;
    const auto lift = [&](uint32_t object) {
        if (m_stood[object].state != State::Away) known.emplace(m_stood[object].key, m_stood[object]);
        m_stood[object] = {};
    };
    for (uint32_t object = follows ? count : 0; object < m_stood.size(); ++object) lift(object);
    m_stood.resize(count);
    for (const uint32_t object : objects.changed) {
        if (m_stood[object].key != objects.keys[object]) lift(object);
    }
    const auto settled = [&](uint32_t object) { return object >= count || m_stood[object].state != State::Moves; };
    m_moving.erase(std::remove_if(m_moving.begin(), m_moving.end(), settled), m_moving.end());

    for (const uint32_t object : follows ? objects.changed : objects.scene) {
        const auto stood = known.find(objects.keys[object]);
        if (stood == known.end()) continue;
        m_stood[object] = stood->second;
        if (m_stood[object].state == State::Moves) m_moving.push_back(object);
        known.erase(stood);
    }
    for (const auto& [key, stood] : known) clear(stood, !now.still);
}

void GLSnowGround::clear(const Stood& stood, bool left) {
    if (stood.state != State::Stands) return;
    markStale(stood.box);
    if (left && !stood.fixed) m_leaving.push_back({stood.mesh, stood.model, stood.box});
}

GLSnowGround::Stood GLSnowGround::lookAt(const Moment& now, uint32_t object) const {
    Stood seen;
    const ObjectDraw& draw = now.objects.draws[object];
    // A figure shakes the snow off, and what the wind bends is a plant.
    if (m_listed[object] == Listed::No || draw.water != 0 || !draw.stopsWeather()) return seen;
    const GLMaterial* material = now.mirror.getMaterial(draw.material);
    const bool isSolid = !material || material->type() == MaterialType::Opaque || material->type() == MaterialType::AlphaMask;
    // What casts no shadow and is not solid is light alone, such as a glow or a lamp's cone.
    if (m_listed[object] == Listed::Shadowless && !isSolid) return seen;
    seen.mesh = draw.fixed ? now.objects.meshAt(object, MeshAsset::distanceSpanning(LEVEL_ERROR)) : now.objects.bases[object];
    GLCasterLook look;
    look.follow(seen.mesh, draw.material, now.mirror);
    if (!look.shape || look.shape->isSkinned()) return seen;
    seen.key   = now.objects.keys[object];
    seen.drawn = look.drawn;
    seen.state = State::Stands;
    seen.fixed = draw.fixed;
    seen.sheet = material && material->doubleSided();
    seen.since = now.seconds;
    seen.model = now.objects.models[object];
    seen.first = seen.model;
    seen.box   = now.objects.bounds[object];
    return seen;
}

void GLSnowGround::note(const Moment& now, uint32_t object) {
    Stood seen = lookAt(now, object);
    Stood& stood = m_stood[object];
    const bool known = stood.state != State::Away && seen.state != State::Away && stood.key == seen.key;
    const bool moved = !known || isApart(stood.model, seen.model, STIRS);
    if (!moved && stood.drawn == seen.drawn && stood.sheet == seen.sheet) return;

    clear(stood, moved && !now.still);
    if (known && !(moved && now.still)) {
        seen.first = stood.first;
        seen.bare  = stood.bare || isApart(seen.first, seen.model, MOVES_ON);
    }
    if (known && !moved) {
        // Drawn from another copy.
        seen.state = stood.state;
        seen.since = stood.since;
    } else if (seen.state != State::Away && !seen.fixed && !now.still) {
        seen.state = State::Moves;
        if (stood.state != State::Moves) m_moving.push_back(object);
    }
    if (seen.state == State::Stands) markStale(seen.box);
    stood = std::move(seen);
}

void GLSnowGround::markStale(const Math::AABB& box) {
    if (!box.valid()) return;
    auto [from, to] = tilesOf(box);
    from = glm::max(from, m_from);
    to   = glm::min(to, m_from + SIDE);
    for (int y = from.y; y < to.y; ++y) {
        for (int x = from.x; x < to.x; ++x) m_tiles[slotOf({x, y})].stale = true;
    }
}

bool GLSnowGround::isFresh(const Math::AABB& box) const {
    auto [from, to] = tilesOf(box);
    from = glm::max(from, m_from);
    to   = glm::min(to, m_from + SIDE);
    for (int y = from.y; y < to.y; ++y) {
        for (int x = from.x; x < to.x; ++x) {
            if (m_tiles[slotOf({x, y})].stale) return false;
        }
    }
    return true;
}

size_t GLSnowGround::slotOf(const glm::ivec2& tile) {
    return static_cast<size_t>(wrapped(tile.y) * SIDE + wrapped(tile.x));
}

bool GLSnowGround::moveToEye() {
    const glm::ivec2 before = std::exchange(m_from, glm::ivec2(glm::round(glm::vec2(m_eye.x, m_eye.z) / TILE_SIZE)) - SIDE / 2);
    const bool leapt = !m_empty && glm::any(glm::greaterThanEqual(glm::abs(m_from - before), glm::ivec2(SIDE / 2)));
    if (m_map.size() == 0) m_map = Vkm::OpenGL::Buffer("snow_ground", RES * RES * 3 * sizeof(float), nullptr, 0);
    bind();
    m_keep.setUniform1i("u_empties", 1);
    bool empties = false;
    for (int i = 0; i < SIDE * SIDE; ++i) {
        const glm::ivec2 shows = m_from + glm::ivec2(i % SIDE, i / SIDE);
        Tile& tile = m_tiles[slotOf(shows)];
        if (!m_empty && tile.shows == shows) continue;
        tile    = {shows, true};
        empties = true;
        m_keep.setUniform2iv("u_first", static_cast<int>(TILE) * shows);
        m_keep.dispatch(TILE / GLBindings::ComputeGroups::IMAGE, TILE / GLBindings::ComputeGroups::IMAGE);
    }
    m_empty = false;
    if (empties) Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    return leapt;
}

void GLSnowGround::pickTiles(uint32_t most) {
    m_turn.clear();
    for (const Tile& tile : m_tiles) {
        if (tile.stale) m_turn.push_back(tile.shows);
    }
    const glm::vec2 at = glm::vec2(m_eye.x, m_eye.z) / TILE_SIZE - 0.5f;
    const auto far = [&](const glm::ivec2& tile) {
        const glm::vec2 off = glm::vec2(tile) - at;
        return glm::dot(off, off);
    };
    std::sort(m_turn.begin(), m_turn.end(), [&](const glm::ivec2& a, const glm::ivec2& b) { return far(a) < far(b); });
    if (m_turn.size() > most) m_turn.resize(most);
}

void GLSnowGround::makeTargets() {
    if (m_drawn[TOPS]) return;
    const auto make = [](const char* name, GLenum format) {
        return std::make_unique<Vkm::OpenGL::Texture>(name, Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, format, DRAWN, DRAWN});
    };
    m_depth         = make("snow_depth", GL_DEPTH_COMPONENT32F);
    m_drawn[TOPS]   = make("snow_tops", GL_RG32F);
    m_drawn[GROUND] = make("snow_under", GL_RG32F);
    m_drawn[COVERS] = make("snow_covers", GL_RG16F);
    m_levels[0]     = make("snow_level_along", GL_R32F);
    m_levels[1]     = make("snow_level", GL_R32F);
    for (const Look look : {TOPS, GROUND, COVERS}) m_targets[look].attach(GL_COLOR_ATTACHMENT0, *m_drawn[look]);
    for (const Look look : {TOPS, GROUND}) m_targets[look].attach(GL_DEPTH_ATTACHMENT, *m_depth);
}

void GLSnowGround::gather(const SnowDrawing& drawing) {
    m_list.clear();
    m_over.resize(std::max(m_over.size(), m_turn.size()));
    m_runs.resize(m_over.size());
    for (auto& over : m_over) over.clear();
    m_round.assign(m_over.size(), Math::AABB::empty());
    std::array<uint8_t, TILES * TILES> turns;  // 1 + a tile's place in m_turn, by its slot
    turns.fill(0);
    for (size_t turn = 0; turn < m_turn.size(); ++turn) turns[slotOf(m_turn[turn])] = static_cast<uint8_t>(turn + 1);
    for (uint32_t object = 0; object < m_stood.size(); ++object) {
        if (m_stood[object].state != State::Stands) continue;
        auto [from, to] = tilesOf(m_stood[object].box);
        from = glm::max(from, m_from);
        to   = glm::min(to, m_from + SIDE);
        for (int y = from.y; y < to.y; ++y) {
            for (int x = from.x; x < to.x; ++x) {
                const uint8_t turn = turns[slotOf({x, y})];
                if (turn == 0) continue;
                m_over[turn - 1u].push_back(object);
                m_round[turn - 1u].expand(m_stood[object].box);
            }
        }
    }
    for (size_t turn = 0; turn < m_turn.size(); ++turn) {
        std::vector<Run>& runs = m_runs[turn];
        runs.clear();
        for (const bool sheet : {false, true}) {
            for (const uint32_t object : m_over[turn]) {
                const Stood& stood = m_stood[object];
                const GLMesh* mesh = stood.sheet == sheet ? drawing.mirror.getMesh(stood.mesh) : nullptr;
                if (!mesh) continue;
                const uint32_t command = static_cast<uint32_t>(m_list.commands().size());
                if (runs.empty() || runs.back().sheet != sheet || runs.back().bare != stood.bare || runs.back().mesh->page() != mesh->page()) runs.push_back({mesh, sheet, stood.bare, command, 0});
                m_list.commands().push_back(mesh->command(1, static_cast<uint32_t>(m_list.instances().size())));
                m_list.instances().push_back(object);
                ++runs.back().count;
            }
        }
    }
}

void GLSnowGround::drawTile(size_t turn) {
    const glm::ivec2 tile = m_turn[turn];
    m_tiles[slotOf(tile)].stale = false;
    m_keep.setUniform2iv("u_first", static_cast<int>(TILE) * tile);
    m_keep.setUniform1i("u_empties", m_runs[turn].empty() ? 1 : 0);
    constexpr uint32_t GROUPS = TILE / GLBindings::ComputeGroups::IMAGE;
    if (m_runs[turn].empty()) {
        m_keep.dispatch(GROUPS, GROUPS);
        return;
    }
    Vkm::OpenGL::setViewport(0, 0, DRAWN, DRAWN);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GL_GREATER);
    const glm::vec4 nothing(NONE, 1.0f, 0.0f, 0.0f);
    m_targets[TOPS].clearColor(0, nothing);
    m_targets[TOPS].clearDepth(0.0f);
    drawRuns(turn, TOPS);

    m_drawn[TOPS]->bindSlot(GLBindings::SnowTextureSlots::TOPS);
    for (const int along : {0, 1}) {
        m_levels[along]->bindImage(0, GL_WRITE_ONLY);
        m_levels[0]->bindSlot(GLBindings::SnowTextureSlots::LEVEL);
        m_level.setUniform1i("u_along", along);
        const uint32_t groups = GLBindings::ComputeGroups::covering(DRAWN, GLBindings::ComputeGroups::IMAGE);
        m_level.dispatch(groups, groups);
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
    m_levels[1]->bindSlot(GLBindings::SnowTextureSlots::LEVEL);

    m_targets[GROUND].clearColor(0, nothing);
    m_targets[GROUND].clearDepth(0.0f);
    drawRuns(turn, GROUND);
    m_drawn[GROUND]->bindSlot(GLBindings::SnowTextureSlots::GROUND);
    m_targets[COVERS].clearColor(0, glm::vec4(0.0f));
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE);
    drawRuns(turn, COVERS);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setDepthTest(true);

    m_drawn[COVERS]->bindSlot(GLBindings::SnowTextureSlots::COVERS);
    m_keep.dispatch(GROUPS, GROUPS);
}

void GLSnowGround::drawRuns(size_t turn, Look look) {
    Vkm::OpenGL::Shader& program = m_programs[look];
    m_targets[look].bind();
    program.bind();
    program.setUniform2fv("u_corner", TILE_SIZE * glm::vec2(m_turn[turn]) - LOOKS_FAR);
    program.setUniform2fv("u_heights", {m_round[turn].min.y, m_round[turn].max.y});
    for (const Run& run : m_runs[turn]) {
        // A sheet says nothing of what is under it.
        if (look == COVERS && run.sheet) continue;
        if (look != COVERS) program.setUniform1i("u_bare", run.bare ? 1 : 0);
        m_list.draw(*run.mesh, run.first, run.count);
    }
}

} // namespace Vkm::Engine
