// The lightmap baker alone, run frame by frame over meshes and lights made here, its pages read back texel by texel.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "ecs/settings/environment.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_programs.h"
#include "offline/capture/gl_caster_depth.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_capture_settle.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_lightmap_baker.h"
#include "resource/resource_manager.h"
#include "storage/gl_held_objects.h"
#include "storage/light/gl_lightmaps.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t PAGE = GLLightmaps::PAGE_SIZE;

constexpr float DETAIL = BakedLightSettings{}.detail;

// The side, in meters, of a level plate whose square is @p side texels at DETAIL.
constexpr float acrossFor(uint32_t side) { return static_cast<float>(side - 2 * GLLightmapBaker::GUTTER) / DETAIL; }

// It receives if its mesh is unwrapped.
struct Fixed {
    MeshHandle mesh;
    glm::mat4  model{1.0f};
    bool       casts = false;
};

// A receiver's square on its page, gutter included.
struct Square {
    int      page = -1;
    uint32_t x    = 0;
    uint32_t y    = 0;
    uint32_t side = 0;

    bool operator==(const Square& other) const {
        return page == other.page && x == other.x && y == other.y && side == other.side;
    }
};

// What a page holds, read back: the lights' channels and the sky, 0 to 1.
struct Texels {
    std::vector<float> mask;  // CHANNELS a texel; one with no layer is lit.
    std::vector<float> sky;

    bool operator==(const Texels& other) const { return mask == other.mask && sky == other.sky; }
};

class LightmapBake {
    public:
        static constexpr int PIECES = 16;  // The most pieces a frame takes.
        static constexpr int REST   = 4;   // The frames CAPTURE_REST lasts.

        // What the cull does to the objects' indices as a bake runs.
        enum class Cull {
            Still,
            Trades,      ///< The first two trade theirs in every frame. Both cast, or neither.
            TradesOnce,  ///< They trade once, as the bake places its objects.
            Moves,       ///< The first goes up to a spare index, then down to another.
            Relists      ///< Every object is listed as changed in every frame.
        };

        LightmapBake() {
            // The depth convention GLBackend::init sets.
            Vkm::OpenGL::setClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
            m_view.environment  = &m_environment;
            m_view.frameSeconds = CAPTURE_REST / static_cast<float>(REST);
        }

        // Returns the frames it took.
        int bake(
            const std::vector<Fixed>& meshes,
            const std::vector<LightData>& lights,
            const std::function<void(const RenderReadiness&)>& each = {}
        ) {
            hold(meshes, lights);
            constexpr int MOST = 100000;
            // A light moved is due its bake once it has rested, and not pending before.
            constexpr int RESTED = REST + 1;
            for (int frame = 1; frame < MOST; ++frame) {
                step();
                if (each) each(m_baker.progress());
                if (frame > RESTED && !m_baker.pending()) return frame;
            }
            REQUIRE(!m_baker.pending());
            return MOST;
        }

        void cull(Cull does) { m_cull = does; }

        void wide(bool on) { m_wide = on; }

        void covered(bool on) {
            m_covered = on;
            if (on) m_baker.arrive();
        }

        uint32_t arrivalLeft() const { return m_baker.arrivalLeft(); }

        void give(const std::vector<Fixed>& meshes, const std::vector<LightData>& lights) {
            hold(meshes, lights);
        }

        // Takes the plan's first parts, which list the receivers and place them, a piece a frame.
        void layOut() {
            constexpr uint32_t LAID_OUT = 2;
            constexpr int MOST = 100000;
            m_onePiece = true;
            for (int frame = 0; m_baker.plannedParts() != LAID_OUT; ++frame) {
                REQUIRE(frame < MOST);
                step();
            }
            m_onePiece = false;
        }

        void frame() { step(); }

        void relight(const std::vector<LightData>& lights) { m_view.lists.lights = lights; }

        void startOver() {
            m_baker.invalidate(m_spent);
            m_maps.clear();
        }

        std::vector<Square> squares() {
            m_maps.prepare(m_objects, m_mirror, m_stream);
            m_maps.bindObjects();
            GLint buffer = 0;
            constexpr GLuint BINDING = GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP;
            glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, BINDING, &buffer);
            std::vector<GLLightmaps::ObjectLightmap> placed(m_objects.draws.size());
            const auto bytes = static_cast<GLsizeiptr>(placed.size() * sizeof(placed[0]));
            glGetNamedBufferSubData(static_cast<GLuint>(buffer), 0, bytes, placed.data());
            std::vector<Square> squares;
            for (const GLLightmaps::ObjectLightmap& at : placed) {
                const glm::uvec4 texels(glm::round(at.scaleOffset * static_cast<float>(PAGE)));
                constexpr uint32_t GUTTER = GLLightmapBaker::GUTTER;
                squares.push_back({at.page.x, texels.z - GUTTER, texels.w - GUTTER, texels.x + 2 * GUTTER});
            }
            return squares;
        }

        Texels page(uint32_t page, uint32_t level = 0) const {
            const uint32_t layers = m_maps.shownLayers();
            const auto read = [&](int channel) {
                return readTexels(m_maps.shownPages(), level, page * layers + GLLightmaps::layerOf(channel), 1);
            };
            Texels texels;
            texels.sky = read(GLLightmaps::SKY);
            texels.mask.assign(texels.sky.size() * GLLightmaps::CHANNELS, 1.0f);
            for (int channel = 0; GLLightmaps::layerOf(channel) < layers; ++channel) {
                const std::vector<float> lit = read(channel);
                for (size_t i = 0; i < lit.size(); ++i) texels.mask[i * GLLightmaps::CHANNELS + channel] = lit[i];
            }
            return texels;
        }

        // Where the object now at @p o was given; past them all for a spare one.
        uint32_t givenAt(uint32_t o) const { return static_cast<uint32_t>(m_objects.keys[o]); }

        // In texels a meter.
        void detail(float texels) { m_environment.bakedLight.detail = texels; }

        ResourceManager& resources() { return m_resources; }
        const GLLightmaps& maps() const { return m_maps; }
        const GLLightmapBaker& baker() const { return m_baker; }

    private:
        void hold(const std::vector<Fixed>& meshes, const std::vector<LightData>& lights) {
            const uint64_t serial = m_objects.serial;
            m_objects             = {};
            m_objects.serial      = serial + 1;
            m_objects.fixedSerial = serial + 1;
            for (const bool casting : {true, false}) {
                for (uint32_t o = 0; o < meshes.size(); ++o) {
                    if (meshes[o].casts == casting) m_objects.scene.push_back(o);
                }
                if (casting) m_objects.casterCount = m_objects.fixedCasterCount = static_cast<uint32_t>(m_objects.scene.size());
            }
            for (const Fixed& each : meshes) {
                m_mirror.ensureDrawn(each.mesh, m_look, m_resources);
                ObjectDraw draw;
                draw.mesh     = each.mesh;
                draw.material = m_look;
                draw.fixed    = true;
                m_objects.draws.push_back(draw);
                m_objects.models.push_back(each.model);
                m_objects.skinFirst.push_back(0u);
                m_objects.bounds.push_back(Math::transform(each.model, m_resources.get(each.mesh).bounds));
                m_objects.bases.push_back(each.mesh);
                m_objects.keys.push_back((uint64_t(each.mesh.id()) + 1) << 32 | m_objects.keys.size());
            }
            // The two spare indices Cull::Moves takes the first object to, with keys of their own.
            for (int spare = 0; m_cull == Cull::Moves && spare < 2; ++spare) {
                m_objects.draws.push_back(m_objects.draws[0]);
                m_objects.models.push_back(m_objects.models[0]);
                m_objects.skinFirst.push_back(0u);
                m_objects.bounds.push_back(m_objects.bounds[0]);
                m_objects.bases.push_back(m_objects.bases[0]);
                m_objects.keys.push_back(~uint64_t(0) - m_objects.keys.size());
            }
            m_moves             = 0;
            m_view.objects      = &m_objects;
            m_view.lists.lights = lights;
        }

        void step() {
            m_maps.beginFrame(false, m_stream, m_spent);
            m_placed.upload(m_objects, false, m_stream);
            m_maps.prepare(m_objects, m_mirror, m_stream);
            m_fixed.follow(m_objects, m_mirror);
            const GLBakeFrame frame{m_view, m_mirror, m_placed, m_stream, m_fixed, m_spent, m_covered};
            m_baker.update(frame);
            for (int piece = 0; piece < (m_onePiece ? 1 : PIECES); ++piece) {
                const std::optional<FrameJob::Piece> next = m_baker.next(frame);
                if (!next) break;
                const uint64_t most = m_wide ? next->least * 5 / 2 : next->least;
                const RenderReadiness before = m_baker.progress();
                const bool open = m_maps.baking();
                const uint64_t done = m_baker.run(frame, most);
                REQUIRE(done > 0);
                REQUIRE(done <= most);
                // The piece that shows the set ends the bake; before, its units are counted as taken, never more than it owes.
                if (open && !m_maps.baking()) continue;
                const RenderReadiness after = m_baker.progress();
                REQUIRE(after.done <= after.total);
                if (after.total == before.total) REQUIRE(after.done >= before.done);
            }
            m_stream.endFrame();
            // As the backend frees what the bake let go of, but all that is due at once.
            m_spent.endFrame();
            while (m_spent.due()) m_spent.run(UINT64_MAX);
            // The next frame: nothing changed but the trades and moves below.
            m_objects.allChanged = m_cull == Cull::Relists;
            m_objects.changed.clear();
            m_objects.remade.clear();
            if (m_cull == Cull::Trades && m_baker.pending()) trade(0, 1);
            if (m_cull == Cull::Moves && m_maps.baking()) move();
            if (m_cull == Cull::TradesOnce && m_maps.placing() && m_maps.bakePlacedCount() > 1) {
                trade(0, 1);
                m_cull = Cull::Still;
            }
            ++m_objects.serial;
        }

        void trade(uint32_t a, uint32_t b) {
            std::swap(m_objects.models[a], m_objects.models[b]);
            std::swap(m_objects.bounds[a], m_objects.bounds[b]);
            std::swap(m_objects.draws[a], m_objects.draws[b]);
            std::swap(m_objects.keys[a], m_objects.keys[b]);
            std::swap(m_objects.bases[a], m_objects.bases[b]);
            for (uint32_t& o : m_objects.scene) o = o == a ? b : o == b ? a : o;
            m_objects.changed = {std::min(a, b), std::max(a, b)};
            m_objects.remade  = m_objects.changed;
            ++m_objects.fixedSerial;
        }

        void move() {
            const auto last = static_cast<uint32_t>(m_objects.keys.size()) - 1;
            const uint32_t first = last - 1;
            const auto to = [&](uint32_t from, uint32_t at) {
                m_objects.models[at] = m_objects.models[from];
                m_objects.bounds[at] = m_objects.bounds[from];
                m_objects.draws[at]  = m_objects.draws[from];
                m_objects.keys[at]   = m_objects.keys[from];
                m_objects.bases[at]  = m_objects.bases[from];
                for (uint32_t& o : m_objects.scene) o = o == from ? at : o;
                m_objects.changed = {std::min(from, at), std::max(from, at)};
                m_objects.remade  = m_objects.changed;
                ++m_objects.fixedSerial;
            };
            const auto taken = [&](uint32_t at) {
                m_objects.keys[at] = ~uint64_t(0) - at;
                m_objects.changed  = {at};
                m_objects.remade   = {at};
            };
            const uint32_t move = m_moves++;
            if (move == 0) to(0, last);
            if (move == 1) taken(0);
            if (move == 2) to(last, first);
            if (move == 3) taken(last);
        }

    private:
        Probes                  m_gpu;  // First: the programs below are built with its prelude.
        ResourceManager         m_resources;
        MaterialHandle          m_look     = material(m_resources, "test:look", glm::vec3(0.5f));
        GLAssetPrograms         m_uploads;
        GLSpentTextures         m_spent;
        GLAssetMirror           m_mirror{m_uploads, m_spent};
        RenderObjects           m_objects;
        Environment             m_environment;
        RenderView              m_view;
        GLFixedWorld            m_fixed;
        Vkm::OpenGL::StreamRing m_stream;
        GLObjectBuffer          m_placed;
        GLShadowPrograms        m_programs;
        GLCasterDepth           m_casters{m_programs};
        GLLightmaps             m_maps;
        GLLightmapBaker         m_baker{m_casters, m_maps};
        Cull                    m_cull     = Cull::Still;
        uint32_t                m_moves    = 0;
        bool                    m_wide     = false;
        bool                    m_onePiece = false;
        bool                    m_covered  = false;
};

class BakeTargets {
    public:
        BakeTargets() {
            s_label = std::exchange(glad_glObjectLabel, label);
            s_free  = std::exchange(glad_glDeleteTextures, free);
        }

        ~BakeTargets() {
            glad_glObjectLabel    = s_label;
            glad_glDeleteTextures = s_free;
            s_held.clear();
        }

        BakeTargets(const BakeTargets& other) = delete;
        BakeTargets& operator=(const BakeTargets& other) = delete;

        BakeTargets(BakeTargets && other) = delete;
        BakeTargets& operator=(BakeTargets && other) = delete;

    public:
        size_t held() const { return s_held.size(); }

    private:
        static void GLAPIENTRY label(GLenum kind, GLuint name, GLsizei length, const GLchar* text) {
            if (kind == GL_TEXTURE && std::string(text).rfind("lightmap_bake_", 0) == 0) s_held.insert(name);
            s_label(kind, name, length, text);
        }

        static void GLAPIENTRY free(GLsizei count, const GLuint* names) {
            for (GLsizei i = 0; i < count; ++i) s_held.erase(names[i]);
            s_free(count, names);
        }

    private:
        inline static PFNGLOBJECTLABELPROC    s_label = nullptr;
        inline static PFNGLDELETETEXTURESPROC s_free  = nullptr;
        inline static std::set<GLuint>        s_held;
};

MeshAsset plate(float across, bool up = true) {
    MeshAsset mesh;
    const glm::vec2 corners[] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (const glm::vec2& at : corners) {
        Vertex corner{};
        corner.position = {(at.x - 0.5f) * across, 0.0f, (at.y - 0.5f) * across};
        corner.normal   = {0.0f, up ? 1.0f : -1.0f, 0.0f};
        mesh.vertices.push_back(corner);
        mesh.lightmapUVs.push_back(at);
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.computeAndSetBounds();
    return mesh;
}

// The engine's cube with no lightmap coordinates, so it receives nothing.
MeshAsset block() {
    MeshAsset mesh = engineShape(EngineShapes::CUBE);
    mesh.lightmapUVs.clear();
    return mesh;
}

glm::mat4 placed(const glm::vec3& at, const glm::vec3& scale = glm::vec3(1.0f)) {
    return glm::scale(glm::translate(glm::mat4(1.0f), at), scale);
}

LightData sun(const glm::vec3& travels) {
    LightData light;
    light.entitySlot   = 1;
    light.direction    = glm::normalize(travels);
    light.sourceRadius = 0.01f;
    light.shadows      = LightShadows::Baked;
    return light;
}

LightData lamp(const glm::vec3& at, float radius, uint32_t slot = 2) {
    LightData light;
    light.type         = LightType::Point;
    light.entitySlot   = slot;
    light.position     = at;
    light.radius       = radius;
    light.sourceRadius = 0.1f;
    light.shadows      = LightShadows::Baked;
    return light;
}

float apart(const Texels& page, const Square& square, const Texels& firstPage, const Square& first) {
    float most = 0.0f;
    for (uint32_t y = 0; y < square.side; ++y) {
        for (uint32_t x = 0; x < square.side; ++x) {
            const size_t here  = size_t(square.y + y) * PAGE + square.x + x;
            const size_t there = size_t(first.y + y) * PAGE + first.x + x;
            most = std::max(most, std::abs(page.sky[here] - firstPage.sky[there]));
            for (size_t c = 0; c < 4; ++c) {
                most = std::max(most, std::abs(page.mask[here * 4 + c] - firstPage.mask[there * 4 + c]));
            }
        }
    }
    return most;
}

// The most the filter's lit share can be off the share of the sun's disk past a straight edge, for a disk of @p radius map texels. Its taps, one a covered texel up to 256, lie as shaders/opengl/offline/lightmap/shadow lays them (Vogel).
float filterOff(float radius) {
    constexpr int MOST   = 256;
    constexpr int WAYS   = 32;
    constexpr int PLACES = 256;
    const int taps = std::min(static_cast<int>(glm::pi<float>() * (radius + 1.0f) * (radius + 1.0f)), MOST);
    const float golden = glm::pi<float>() * (3.0f - std::sqrt(5.0f));
    float most = 0.0f;
    for (int w = 0; w < WAYS; ++w) {
        const float turn = glm::pi<float>() * static_cast<float>(w) / static_cast<float>(WAYS);
        const glm::vec2 way(std::cos(turn), std::sin(turn));
        for (int k = 0; k <= PLACES; ++k) {
            const float u = 2.0f * static_cast<float>(k) / static_cast<float>(PLACES) - 1.0f;
            int past = 0;
            for (int i = 0; i < taps; ++i) {
                const float r = std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(taps));
                const float t = static_cast<float>(i) * golden;
                past += glm::dot(r * glm::vec2(std::cos(t), std::sin(t)), way) > u ? 1 : 0;
            }
            const float area = (std::acos(u) - u * std::sqrt(1.0f - u * u)) / glm::pi<float>();
            most = std::max(most, std::abs(static_cast<float>(past) / static_cast<float>(taps) - area));
        }
    }
    return most;
}

std::array<float, 5> darkest(const Texels& page, const Square& square) {
    std::array<float, 5> least;
    least.fill(1.0f);
    for (uint32_t y = square.y; y < square.y + square.side; ++y) {
        for (uint32_t x = square.x; x < square.x + square.side; ++x) {
            const size_t at = size_t(y) * PAGE + x;
            for (size_t c = 0; c < 4; ++c) least[c] = std::min(least[c], page.mask[at * 4 + c]);
            least[4] = std::min(least[4], page.sky[at]);
        }
    }
    return least;
}

// A roof on a post over plates on more rows than a piece's bands take, so each of a bake's phases takes several pieces.
std::vector<Fixed> shaded(ResourceManager& r) {
    std::vector<Fixed> meshes{
        {r.add(block(), "test:roof"), placed({1.0f, 2.0f, 0.5f}, {3.0f, 0.4f, 4.0f}), true},
        {r.add(block(), "test:post"), placed({1.0f, 1.0f, 0.5f}, {0.3f, 2.0f, 0.3f}), true}
    };
    const MeshHandle small = r.add(plate(6.0f), "test:plate");
    constexpr int PLATES   = 12;
    for (int i = 0; i < PLATES; ++i) meshes.push_back({small, placed({0.5f * static_cast<float>(i % 4), 0.0f, 0.5f * static_cast<float>(i / 4)})});
    return meshes;
}

// Five plates of a quarter page each in one cell, so each of its draws covers two pages, and a block that shades the first alone.
std::vector<Fixed> overTwoPages(ResourceManager& r) {
    const float across     = acrossFor(PAGE / 2);
    const MeshHandle large = r.add(plate(across), "test:large");
    constexpr float STEP   = 20.0f;
    std::vector<Fixed> meshes;
    for (int i = 0; i < 5; ++i) meshes.push_back({large, placed({STEP * static_cast<float>(i), 0.0f, 0.0f})});
    meshes.push_back({r.add(block(), "test:roof"), placed({0.5f * (STEP - across), 2.0f, 0.0f}, {0.5f * STEP, 0.2f, STEP}), true});
    return meshes;
}

std::vector<LightData> shadedLights() {
    return {sun({0.6f, -1.0f, 0.2f}), lamp({-1.0f, 4.0f, -1.0f}, 12.0f)};
}

} // namespace

TEST("a thing's baked light is the same wherever on a page it lands and however the bake is spread over frames") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const Fixed roof{r.add(block(), "test:roof"), placed({1.0f, 2.0f, 0.5f}, {3.0f, 0.4f, 4.0f}), true};
    const Fixed post{r.add(block(), "test:post"), placed({1.0f, 1.0f, 0.5f}, {0.3f, 2.0f, 0.3f}), true};
    const Fixed small{r.add(plate(6.0f), "test:plate")};
    const uint32_t side = 52;  // The small's squares: 48 texels and their gutters.
    // Each takes a quarter of a page; facing down, it sees no sky.
    const Fixed large{r.add(plate(acrossFor(PAGE / 2), false), "test:large"), placed({0.0f, -1.0f, 0.0f})};

    // A page filled by the large ones, then a shelf of small ones in one place under the roof's edge; then more shelves than BAND_ROWS takes; then one shelf again. The last two take more than each piece's least.
    struct Row {
        uint32_t count;
        bool     wide;
    };
    constexpr uint32_t LARGE = 4;
    const uint32_t shelf     = PAGE / side;
    Texels firstPage;
    Square first;
    for (const auto& [count, wide] : {Row{shelf, false}, Row{(GLLightmapBaker::BAND_ROWS / side + 1) * shelf + 1, true}, Row{shelf, true}}) {
        std::vector<Fixed> meshes(LARGE, large);
        meshes.insert(meshes.end(), count, small);
        meshes.insert(meshes.end(), {roof, post});
        bake.wide(wide);
        bake.bake(meshes, shadedLights());

        const std::vector<Square> squares = bake.squares();
        const Texels page = bake.page(1);
        if (firstPage.sky.empty()) {
            first     = squares[LARGE];
            firstPage = page;
            REQUIRE(first.side == side);
            // The roof hides the sun and the lamp from some of it, and a share of the sky.
            const std::array<float, 5> least = darkest(page, first);
            CHECK(least[0] == 0.0f);
            CHECK(least[1] == 0.0f);
            CHECK(least[4] < 0.75f);
        }
        float most = 0.0f;
        for (uint32_t i = LARGE; i < LARGE + count; ++i) {
            REQUIRE(squares[i].page == 1);
            most = std::max(most, apart(page, squares[i], firstPage, first));
        }
        std::printf("  %u receivers: a texel at most %.4f off the first's\n", count, most);
        // Positions are interpolated over the page, so their last bits depend on the place; a texel may round to the next 8-bit level.
        CHECK(most < 1.5f / 255.0f);
        if (count == shelf) CHECK(page == firstPage);
    }

    // The most a texel of the next level is off the mean of the four under it, in quarter steps of its 8 bits, of @p channels a texel, and how many of the means are not all lit. In steps the mean of four is exact, as floats are not.
    REQUIRE(GLLightmaps::LEVELS == 2);
    const auto offMean = [](const std::vector<float>& from, const std::vector<float>& to, uint32_t channels) {
        constexpr uint32_t SIDE = PAGE / 2;
        const auto step = [](float texel) { return static_cast<int>(std::lround(texel * 255.0f)); };
        int most = 0;
        size_t shaded = 0;
        for (uint32_t y = 0; y < SIDE; ++y) {
            for (uint32_t x = 0; x < SIDE; ++x) {
                for (uint32_t c = 0; c < channels; ++c) {
                    const auto at = [&](uint32_t dx, uint32_t dy) { return step(from[((2 * y + dy) * PAGE + 2 * x + dx) * channels + c]); };
                    const int four = at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1);
                    most = std::max(most, std::abs(4 * step(to[(y * SIDE + x) * channels + c]) - four));
                    shaded += four < 4 * 255;
                }
            }
        }
        return std::make_pair(most, shaded);
    };
    // A level's texel is 8 bits: the mean of four is rounded either way to one, four quarter steps.
    constexpr int ONE = 4;
    const Texels next = bake.page(1, 1);
    const auto [mask, maskShaded] = offMean(firstPage.mask, next.mask, 4);
    const auto [sky, skyShaded]   = offMean(firstPage.sky, next.sky, 1);
    CHECK(maskShaded > 0u);
    CHECK(skyShaded > 0u);
    CHECK(mask <= ONE);
    CHECK(sky <= ONE);
}

TEST("a baked light that came or moved, even as a bake runs, ends as a bake from nothing has it, for far less than a whole bake") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const glm::vec3 across(10.0f, 100.0f, 10.0f);
    const MeshHandle ground = r.add(plate(6.0f), "test:plate"), box = r.add(block(), "test:block");
    // So far apart that each is a cell of its own. The tower shades two from where the sun and the lamp stood, and two from where they move to.
    std::vector<Fixed> meshes{{box, placed({0.0f, across.y / 2.0f, 0.0f}, across), true}};
    const glm::vec2 stands[] = {{60.0f, 0.0f}, {120.0f, 0.0f}, {0.0f, 120.0f}, {0.0f, 260.0f}};
    for (const glm::vec2& at : stands) {
        meshes.push_back({ground, placed({at.x, 0.0f, at.y})});
    }
    // A shelf over the last one, under a lamp that stays and never meets the other, so both have one channel.
    meshes.push_back({box, placed({0.5f, 1.0f, 260.25f}, {1.0f, 0.1f, 1.5f}), true});
    const LightData stays = lamp({0.0f, 3.0f, 260.0f}, 5.0f, 3);
    const std::vector<LightData> stood{sun({0.0f, -100.0f, 275.0f}), lamp({0.0f, 20.0f, -60.0f}, 200.0f), stays};
    const std::vector<LightData> moved{sun({275.0f, -100.0f, 0.0f}), lamp({-60.0f, 20.0f, 0.0f}, 200.0f), stays};
    const auto unitsOf = [&](const std::vector<LightData>& lights) {
        uint32_t most = 0;
        bake.bake(meshes, lights, [&](const RenderReadiness& left) { most = std::max(most, left.total); });
        return most;
    };

    const uint32_t units = unitsOf(moved);
    const Texels whole   = bake.page(0);
    bake.startOver();
    bake.bake(meshes, stood);
    REQUIRE(!(bake.page(0) == whole));
    bake.bake(meshes, moved);
    CHECK(bake.page(0) == whole);

    // The lamp alone, away and back: nothing of the sky is baked again.
    CHECK(4 * unitsOf({moved[0], stood[1], stays}) < units);
    bake.bake(meshes, moved);
    CHECK(bake.page(0) == whole);

    // The lamps come to the sun alone, whose pages hold no layer for them yet.
    bake.startOver();
    bake.bake(meshes, {moved[0]});
    CHECK(bake.maps().shownLayers() == 2u);
    const uint64_t alone = bake.maps().pageBytes();
    bake.bake(meshes, moved);
    CHECK(bake.maps().shownLayers() == 3u);
    CHECK(2 * bake.maps().pageBytes() == 3 * alone);
    CHECK(bake.page(0) == whole);

    // They move once the bake is planned and its units counted (a pending bake counts one), and rest long before the bake ends.
    bool relit = false;
    bake.startOver();
    bake.bake(meshes, stood, [&](const RenderReadiness& progress) {
        if (relit || progress.total <= 1) return;
        bake.relight(moved);
        relit = true;
    });
    REQUIRE(relit);
    CHECK(bake.page(0) == whole);
}

TEST("a thing keeps its baked light whatever index the cull gives it as the bake runs") {
    using Cull = LightmapBake::Cull;
    LightmapBake bake;
    std::vector<Fixed> meshes = overTwoPages(bake.resources());
    // More objects than a frame's pieces place, so a change comes between them.
    constexpr uint32_t MORE = LightmapBake::PIECES * GLHeldObjects::PIECE + 1;
    meshes.insert(meshes.end(), MORE, {bake.resources().add(block(), "test:block")});
    bake.bake(meshes, {});
    const Texels still[] = {bake.page(0), bake.page(1)};
    const std::vector<Square> squares = bake.squares();

    struct Row {
        const char* what;
        Cull        cull;
    };
    constexpr Row ROWS[] = {
        {"two trade places in every frame", Cull::Trades},
        {"two trade places once, already placed", Cull::TradesOnce},
        {"one goes to two others in turn", Cull::Moves},
        {"all are listed again in every frame", Cull::Relists}
    };
    for (const auto& [what, cull] : ROWS) {
        std::printf("  %s\n", what);
        bake.startOver();
        bake.cull(cull);
        bake.bake(meshes, {});
        for (uint32_t page = 0; page < 2; ++page) CHECK(bake.page(page) == still[page]);

        uint32_t strays = 0;
        const std::vector<Square> now = bake.squares();
        for (uint32_t o = 0; o < now.size(); ++o) {
            const uint32_t given = bake.givenAt(o);
            strays += given < squares.size() && !(now[o] == squares[given]);
        }
        CHECK(strays == 0u);
    }
}

TEST("a lightmap bake lets go of what it drew with in the frame it ends in or is cut short, behind the loading screen or in play, and it is freed once no frame in flight draws with it") {
    LightmapBake bake;
    const BakeTargets targets;
    const std::vector<Fixed> meshes = shaded(bake.resources());
    // Let go of in the frame that ended: freed RETIRE_FRAMES frame ends on, the end of that frame the first.
    const auto freed = [&] {
        for (uint32_t frame = 1; frame < RETIRE_FRAMES; ++frame) {
            CHECK(targets.held() > 0u);
            bake.frame();
        }
        CHECK(targets.held() == 0u);
    };
    for (const bool covered : {true, false}) {
        bake.startOver();
        bake.covered(covered);
        size_t most = 0;
        bake.bake(meshes, shadedLights(), [&](const RenderReadiness&) {
            most = std::max(most, targets.held());
        });
        CHECK(most > 0u);
        freed();
    }

    // One begun behind the screen and cut short by another world goes as that world comes.
    bake.startOver();
    bake.covered(true);
    bake.give(meshes, shadedLights());
    for (int frame = 0; frame < 1000 && targets.held() == 0; ++frame) bake.frame();
    REQUIRE(targets.held() > 0u);
    CHECK(bake.arrivalLeft() > 0u);
    bake.startOver();
    CHECK(bake.arrivalLeft() == 0u);
    bake.frame();
    freed();
}

TEST("a lightmap bake goes on to its end though the fixed world changes in every frame as it runs, and the next one is of the world as it rests") {
    LightmapBake bake;
    const std::vector<Fixed> meshes     = shaded(bake.resources());
    const std::vector<LightData> lights = shadedLights();
    // From the plan on the roof rises a little each frame, and a plate the bake draws is gone.
    std::vector<Fixed> changed(meshes.begin(), meshes.end() - 1);
    bake.give(meshes, lights);
    constexpr int MOST = 10000;
    int frames = 0;
    while (!bake.maps().any() && frames < MOST) {
        bake.frame();
        ++frames;
        if (bake.baker().progress().total <= 1) continue;
        changed.front().model[3].y += 0.01f;
        bake.give(changed, lights);
    }
    std::printf("  shown after %d frames\n", frames);
    REQUIRE(frames < MOST);
    CHECK(!bake.baker().resting());

    bake.bake(changed, lights);
    CHECK(bake.baker().resting());
    const Texels rested = bake.page(0);
    bake.startOver();
    bake.bake(changed, lights);
    const Texels whole = bake.page(0);
    size_t off = 0;
    for (size_t i = 0; i < whole.mask.size(); ++i) off += whole.mask[i] != rested.mask[i];
    std::printf("  %zu of the page's values apart\n", off);
    CHECK(off == 0u);
}

TEST_WITH_INFO_LOG("baked lamps that never meet share a channel, and one that meets a lamp in each of them is lit live") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const MeshHandle ground = r.add(plate(6.0f), "test:plate"), shelf = r.add(block(), "test:shelf");
    constexpr uint32_t ROOMS = 10;
    std::vector<Fixed> meshes;
    std::vector<LightData> lamps;
    for (uint32_t room = 0; room < ROOMS; ++room) {
        const glm::vec3 at(12.0f * static_cast<float>(room), 0.0f, 0.0f);
        meshes.push_back({ground, placed(at)});
        meshes.push_back({shelf, placed(at + glm::vec3(0.5f, 1.0f, 0.25f), {1.0f, 0.1f, 1.5f}), true});
        lamps.push_back(lamp(at + glm::vec3(0.0f, 3.0f, 0.0f), 5.5f, 2 + room));
    }
    // As many more in the first room as there are channels, so none is left for the last.
    constexpr uint32_t LAST = ROOMS + GLLightmaps::CHANNELS - 1;
    for (uint32_t i = ROOMS; i <= LAST; ++i) {
        lamps.push_back(lamp({-0.5f * static_cast<float>(i - ROOMS), 3.0f, 0.0f}, 5.5f, 2 + i));
    }
    const auto channel = [&](uint32_t i) { return bake.maps().channelOf(lamps[i].entitySlot, GLLightmaps::shapeOf(lamps[i])); };
    bake.bake(meshes, lamps);
    for (int frame = 0; frame < 2 * LightmapBake::REST; ++frame) bake.frame();
    CHECK(bake.baker().resting());
    for (uint32_t i = ROOMS; i < LAST; ++i) CHECK(channel(i) == static_cast<int>(i - ROOMS) + 1);
    CHECK(channel(LAST) == -1);
    CHECK(countInLog("is lit live") == 1);
    CHECK(countInLog("The baked light of entity " + std::to_string(2 + LAST) + " ") == 1);

    const Texels page = bake.page(0);
    const std::vector<Square> squares = bake.squares();
    CHECK(darkest(page, squares[0])[0] == 0.0f);
    // The lamps' channel alike in each room, the others lit but in the first; the sky is each cell's own.
    float most = 0.0f, others = 1.0f;
    for (uint32_t room = 0; room < ROOMS; ++room) {
        CHECK(channel(room) == 0);
        const Square& here = squares[2 * room];
        for (uint32_t y = 0; y < here.side; ++y) {
            for (uint32_t x = 0; x < here.side; ++x) {
                const size_t at = size_t(here.y + y) * PAGE + here.x + x;
                most = std::max(most, std::abs(page.mask[at * 4] - page.mask[(size_t(squares[0].y + y) * PAGE + squares[0].x + x) * 4]));
                for (size_t c = 1; room > 0 && c < 4; ++c) others = std::min(others, page.mask[at * 4 + c]);
            }
        }
    }
    CHECK(most < 1.5f / 255.0f);
    CHECK(others == 1.0f);

    // One of the first room's goes, and the last takes its channel.
    std::vector<LightData> left = lamps;
    left.erase(left.begin() + ROOMS);
    bake.bake(meshes, left);
    CHECK(channel(LAST) == 1);
    CHECK(channel(0) == 0);
}

TEST("a room's texels are the same alone and in a world ten times as wide") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const std::vector<Fixed> room = shaded(r);
    bake.bake(room, shadedLights());
    const Texels alone  = bake.page(0);
    const Square first  = bake.squares()[2];

    std::vector<Fixed> world = room;
    const MeshHandle wide = r.add(plate(400.0f), "test:wide"), distant = r.add(plate(20.0f), "test:far"), post = r.add(block(), "test:far post");
    world.push_back({wide, placed({0.0f, -3.0f, 0.0f})});
    for (const glm::vec2& at : {glm::vec2(-150.0f, 60.0f), glm::vec2(150.0f, -100.0f), glm::vec2(40.0f, 180.0f)}) {
        world.push_back({distant, placed({at.x, 0.0f, at.y})});
        world.push_back({post, placed({at.x, 5.0f, at.y}, {1.0f, 10.0f, 1.0f}), true});
    }
    bake.bake(world, shadedLights());
    const Square there = bake.squares()[2];
    REQUIRE(there.side == first.side);
    const float most = apart(bake.page(static_cast<uint32_t>(there.page)), there, alone, first);
    std::printf("  a texel at most %.4f off\n", most);
    CHECK(darkest(alone, first)[0] == 0.0f);
    CHECK(most < 1.5f / 255.0f);
}

TEST_WITH_INFO_LOG("a baked thing takes the texels a meter that its scene asks for, or as many as the pages hold, or is lit live") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // One more than an array holds of plates that take a page each. The plan's layout judges it, before any page is made.
    const auto layOutPlates = [&](float across) {
        bake.give(std::vector<Fixed>(GLLightmapBaker::MOST_PAGES + 1, {r.add(plate(across), "test:wide")}), {});
        bake.layOut();
    };
    // A page each even at the least detail.
    layOutPlates(1100.0f);
    CHECK(bake.baker().detail() == BakedLightSettings::LEAST_DETAIL);
    CHECK(countInLog("texels a meter, not") == 1);
    CHECK(countInLog("1 receiver(s) take no baked light") == 1);
    bake.startOver();

    // One whose charts lie apart at more texels than the scene asks for, and one that no page holds.
    constexpr uint32_t LEAST = 128;
    MeshAsset crowded = plate(1.0f), impossible = plate(1.0f);
    crowded.lightmapSide    = LEAST * MeshAsset::LIGHTMAP_PACK_PADDING;
    crowded.chartsOf        = "test:crowded";
    impossible.lightmapSide = PAGE * MeshAsset::LIGHTMAP_PACK_PADDING;
    impossible.chartsOf     = "test:impossible";
    const Fixed none{r.add(std::move(impossible), "test:impossible")};
    const auto inner = [&] { return bake.squares()[0].side - 2 * GLLightmapBaker::GUTTER; };
    bake.bake({{r.add(std::move(crowded), "test:crowded")}, none, none}, {});
    CHECK(inner() == LEAST);
    CHECK(bake.squares()[1].page == -1);
    CHECK(countInLog("takes no baked light") == 1);
    CHECK(countInLog("'test:impossible' takes no baked light") == 1);

    // The last two are out of its range, as a file may say them.
    struct Row {
        float asked;
        float taken;
    };
    const std::vector<Fixed> one{{r.add(plate(8.0f), "test:plate")}};
    for (const auto& [asked, taken] : {
        Row{DETAIL, DETAIL},
        Row{0.5f * DETAIL, 0.5f * DETAIL},
        Row{0.0f, BakedLightSettings::LEAST_DETAIL},
        Row{1e9f, BakedLightSettings::MOST_DETAIL}
    }) {
        std::printf("  %g texels a meter asked for\n", asked);
        bake.detail(asked);
        bake.bake(one, {});
        CHECK(inner() == static_cast<uint32_t>(8.0f * taken));
    }
    CHECK(countInLog("texels a meter, not") == 1);

    // Each over half a page, so a page each, though their texels fit the array's layers.
    bake.detail(DETAIL);
    bake.startOver();
    layOutPlates(255.0f);
    CHECK(bake.baker().detail() == 0.5f * DETAIL);
    CHECK(countInLog("texels a meter, not") == 2);
}

TEST("the ground under a roof or a railing is lit by the share of the sun's disk that it leaves, from however high") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    constexpr float ACROSS = 40.0f;
    const MeshHandle ground = r.add(plate(ACROSS), "test:plate"), caster = r.add(block(), "test:caster");
    // Something @p height meters up over the ground from @p from to @p to, the sun over it.
    struct Row {
        const char* what;
        float       height;
        float       sun;    // Its disk's radius.
        float       from;
        float       to;
        float       edges;  // Those over the ground.
    };
    // The sun's share along the ground's middle, a texel at a time.
    const auto litUnder = [&](const Row& row) {
        LightData shining = sun({0.0f, -1.0f, 0.0f});
        shining.sourceRadius = row.sun;
        const glm::mat4 over = placed({0.5f * (row.from + row.to), row.height, 0.0f}, {row.to - row.from, 0.01f, 100.0f});
        bake.bake({{ground}, {caster, over, true}}, {shining});
        const Square square = bake.squares()[0];
        const Texels page   = bake.page(0);
        std::vector<float> lit;
        for (uint32_t i = GLLightmapBaker::GUTTER; i < square.side - GLLightmapBaker::GUTTER; ++i) {
            lit.push_back(page.mask[(size_t(square.y + square.side / 2) * PAGE + square.x + i) * 4]);
        }
        return lit;
    };
    constexpr Row ROWS[] = {
        {"a roof at 10 m", 10.0f, 0.05f, 0.0f, 100.0f, 1.0f},
        {"a roof at 200 m", 200.0f, 0.05f, 0.0f, 100.0f, 1.0f},
        {"a railing at 200 m", 200.0f, 0.005f, -0.1f, 0.1f, 2.0f}
    };
    for (const Row& row : ROWS) {
        const float reach = row.height * std::tan(row.sun);
        // The share of the sun's disk short of @p t across it.
        const auto shortOf = [reach](float t) {
            const float s = glm::clamp(t / reach, -1.0f, 1.0f);
            return 0.5f + (std::asin(s) + s * std::sqrt(1.0f - s * s)) / glm::pi<float>();
        };
        const auto litAt = [&](float x) { return 1.0f - (shortOf(row.to - x) - shortOf(row.from - x)); };
        const std::vector<float> lit = litUnder(row);
        float most = 0.0f, step = 0.0f, hidden = 0.0f;
        for (size_t i = 0; i < lit.size(); ++i) {
            const float x = (static_cast<float>(i) + 0.5f) / DETAIL - 0.5f * ACROSS;
            most   = std::max(most, std::abs(lit[i] - litAt(x)));
            step   = std::max(step, std::abs(litAt(x + 1.0f / DETAIL) - litAt(x)));
            hidden = std::max(hidden, 1.0f - litAt(x));
        }
        // A texel's worth where the share changes fastest, and what the filter counts off it at each edge; the maps are twice as fine as the receivers.
        const float bound = step + row.edges * filterOff(2.0f * reach * DETAIL);
        std::printf("  %s: at most %.3f off the disk's share, of %.3f allowed; it hides %.3f\n", row.what, most, bound, hidden);
        // One that is missed would be off by all it hides.
        REQUIRE(bound < hidden);
        CHECK(most < bound);
    }

    // A sun of no size leaves no penumbra, though the roof stands above all that the ground's cell holds.
    const std::vector<float> sharp = litUnder({"a roof under a sun of no size", 10.0f, 0.0f, -2.0f, 2.0f, 2.0f});
    CHECK(sharp[sharp.size() / 2] == 0.0f);
    CHECK(sharp[sharp.size() / 8] == 1.0f);
}

TEST("a post's shadow is as it is alone under a roof high above, whose penumbra does not reach it") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    LightData shining  = sun({0.5f, -1.0f, 0.0f});
    shining.sourceRadius = 0.05f;
    std::vector<Fixed> meshes{
        {r.add(plate(20.0f), "test:plate")},
        {r.add(block(), "test:post"), placed({-6.0f, 1.0f, 0.0f}, {1.0f, 2.0f, 1.0f}), true}
    };
    bake.bake(meshes, {shining});
    const Texels alone = bake.page(0);
    const Square first = bake.squares()[0];
    CHECK(darkest(alone, first)[0] == 0.0f);

    // Its shade ends at the plate's right rim, its penumbra twelve meters in.
    constexpr float ROOF = 200.0f;
    meshes.push_back({r.add(block(), "test:roof"), placed({60.0f - 0.5f * ROOF, ROOF, 0.0f}, {100.0f, 0.2f, 100.0f}), true});
    bake.bake(meshes, {shining});
    const Texels under  = bake.page(0);
    const Square square = bake.squares()[0];
    REQUIRE(square.side == first.side);
    // The sun's channel by the post: the roof hides some of the sky from it too.
    float most = 0.0f;
    for (uint32_t y = 0; y < square.side; ++y) {
        for (uint32_t x = 0; x < square.side / 4; ++x) {
            const float lit   = under.mask[(size_t(square.y + y) * PAGE + square.x + x) * 4];
            const float there = alone.mask[(size_t(first.y + y) * PAGE + first.x + x) * 4];
            most = std::max(most, std::abs(lit - there));
        }
    }
    const float right = under.mask[(size_t(square.y + square.side / 2) * PAGE + square.x + square.side - GLLightmapBaker::GUTTER - 1) * 4];
    std::printf("  a texel by the post at most %.4f off; the roof leaves %.2f of the sun at the plate's rim\n", most, right);
    CHECK(right < 0.75f);
    CHECK(most < 1.5f / 255.0f);
}
