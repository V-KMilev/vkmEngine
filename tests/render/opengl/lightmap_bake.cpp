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
#include "asset/gl_texture_pages.h"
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
};

// What a page holds, read back: the lights' channels and the sky, 0 to 1.
struct Texels {
    std::vector<float> mask;  // RGBA
    std::vector<float> sky;
};

class LightmapBake {
    public:
        static constexpr int PIECES = 16;  // The most pieces a frame takes.
        static constexpr int REST   = 4;   // The frames CAPTURE_REST lasts.

        static constexpr uint32_t LAID_OUT = 2;  // The plan's parts that list the receivers and place them.
        static constexpr uint32_t INDEXED  = 3;  // Those and the part that indexes the fixed objects.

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

        // Both cast, or neither.
        void trading(bool on) { m_trading = on; }

        void tradingOnce(bool on) { m_tradingOnce = on; }

        void moving(bool on) { m_moving = on; }

        void wide(bool on) { m_wide = on; }

        void relisting(bool on) { m_relisting = on; }

        void covered(bool on) {
            m_covered = on;
            if (on) m_baker.arrive();
        }

        uint32_t arrivalLeft() const { return m_baker.arrivalLeft(); }

        void give(const std::vector<Fixed>& meshes, const std::vector<LightData>& lights) {
            hold(meshes, lights);
        }

        // Takes the plan's first @p parts, a piece a frame.
        void layOut(uint32_t parts = LAID_OUT) {
            constexpr int MOST = 100000;
            m_onePiece = true;
            for (int frame = 0; m_baker.plannedParts() != parts; ++frame) {
                REQUIRE(frame < MOST);
                step();
            }
            m_onePiece = false;
        }

        void frame() { step(); }

        void frame(const std::function<void(const GLBakeFrame&)>& each) {
            m_each = each;
            step();
            m_each = {};
        }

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

        uint64_t bindBytes(const std::vector<Fixed>& meshes, const std::vector<uint32_t>& receivers) {
            startOver();
            hold(meshes, {});
            constexpr int MOST = 100000;
            for (int frame = 0; !m_maps.baking(); ++frame) {
                REQUIRE(frame < MOST);
                step();
            }
            s_written = 0;
            s_write   = std::exchange(glad_glNamedBufferSubData, write);
            m_maps.bindBakingObjects(m_objects, receivers);
            glad_glNamedBufferSubData = s_write;
            return s_written;
        }

        Texels page(uint32_t layer, uint32_t level = 0) const {
            return {readTexels(m_maps.shownPages(), level, layer, 4), readTexels(m_maps.shownSky(), level, layer, 1)};
        }

        std::pair<RenderReadiness, uint64_t> ending() const { return m_ending; }

        uint32_t mostPlanned() const { return m_mostPlanned; }

        // In texels a meter.
        void detail(float texels) { m_environment.bakedLight.detail = texels; }

        ResourceManager& resources() { return m_resources; }
        const GLLightmaps& maps() const { return m_maps; }
        const GLLightmapBaker& baker() const { return m_baker; }

    private:
        static void GLAPIENTRY write(GLuint buffer, GLintptr offset, GLsizeiptr bytes, const void* data) {
            s_written += static_cast<uint64_t>(bytes);
            s_write(buffer, offset, bytes, data);
        }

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
            // The two spare indices moving() takes the first object to, with keys of their own.
            for (int spare = 0; m_moving && spare < 2; ++spare) {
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
            if (m_each) m_each(frame);
            for (int piece = 0; piece < (m_onePiece ? 1 : PIECES); ++piece) {
                const std::optional<FrameJob::Piece> next = m_baker.next(frame);
                if (!next) break;
                const uint64_t most = m_wide ? next->least * 5 / 2 : next->least;
                const RenderReadiness before = m_baker.progress();
                const uint32_t planned = m_baker.plannedParts();
                const bool open = m_maps.baking();
                const uint64_t done = m_baker.run(frame, most);
                REQUIRE(done > 0);
                REQUIRE(done <= most);
                m_mostPlanned = std::max(m_mostPlanned, m_baker.plannedParts() - planned);
                // The piece that shows the set ends the bake; before, its units are counted as taken, never more than it owes.
                if (open && !m_maps.baking()) {
                    m_ending = {before, done};
                    continue;
                }
                const RenderReadiness after = m_baker.progress();
                REQUIRE(after.done <= after.total);
                if (after.total == before.total) REQUIRE(after.done >= before.done);
            }
            m_stream.endFrame();
            // As the backend frees what the bake let go of, but all that is due at once.
            m_spent.endFrame();
            while (m_spent.due()) m_spent.run(UINT64_MAX);
            // The next frame: nothing changed but the trades and moves below.
            m_objects.allChanged = m_relisting;
            m_objects.changed.clear();
            m_objects.remade.clear();
            if (m_trading && m_baker.pending()) trade(0, 1);
            if (m_moving && m_maps.baking()) move();
            if (m_tradingOnce && m_maps.placing() && m_maps.bakePlacedCount() > 1) {
                trade(0, 1);
                m_tradingOnce = false;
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
        MaterialHandle          m_look = material(m_resources, "test:look", glm::vec3(0.5f));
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
        bool                    m_trading     = false;
        bool                    m_moving      = false;
        bool                    m_tradingOnce = false;
        uint32_t                m_moves       = 0;
        bool                    m_wide        = false;
        bool                    m_relisting   = false;
        bool                    m_onePiece    = false;
        bool                    m_covered     = false;
        std::function<void(const GLBakeFrame&)> m_each;
        std::pair<RenderReadiness, uint64_t> m_ending;
        uint32_t                m_mostPlanned = 0;

        inline static uint64_t                    s_written = 0;
        inline static PFNGLNAMEDBUFFERSUBDATAPROC s_write   = nullptr;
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

TEST("a receiver's lightmap is the same wherever its page packs it, the rows of a bake's next piece and of a page after a full one too, and as others come and go") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const Fixed roof{r.add(block(), "test:roof"), placed({1.0f, 2.0f, 0.5f}, {3.0f, 0.4f, 4.0f}), true};
    const Fixed small{r.add(plate(6.0f), "test:plate")};
    const uint32_t side = 52;  // The small's squares: 48 texels and their gutters.
    // Each takes a quarter of a page; facing down, it sees no sky.
    const Fixed large{r.add(plate(acrossFor(PAGE / 2), false), "test:large"), placed({0.0f, -1.0f, 0.0f})};
    const std::vector<LightData> lights{sun({0.6f, -1.0f, 0.2f}), lamp({-1.0f, 4.0f, -1.0f}, 12.0f)};

    // A page filled by the large ones, then a shelf of small ones in one place under the roof's edge; then more shelves than BAND_ROWS takes; then one shelf again.
    constexpr uint32_t LARGE = 4;
    const uint32_t shelf     = PAGE / side;
    Texels firstPage;
    Square first;
    for (const uint32_t count : {shelf, (GLLightmapBaker::BAND_ROWS / side + 1) * shelf + 1, shelf}) {
        std::vector<Fixed> meshes(LARGE, large);
        meshes.insert(meshes.end(), count, small);
        meshes.push_back(roof);
        bake.bake(meshes, lights);

        const std::vector<Square> squares = bake.squares();
        const Texels page = bake.page(1);
        if (firstPage.sky.empty()) {
            first     = squares[LARGE];
            firstPage = page;
            REQUIRE(first.side == side);
            // The roof hides the sun and the lamp from some of it, and a share of the sky.
            const std::array<float, 5> least = darkest(page, first);
            std::printf("  darkest: the sun %.2f, the lamp %.2f, the sky %.2f\n", least[0], least[1], least[4]);
            CHECK(least[0] == 0.0f);
            CHECK(least[1] == 0.0f);
            CHECK(least[4] < 0.75f);
        }
        float most    = 0.0f;
        uint32_t rows = 0;
        for (uint32_t i = LARGE; i < LARGE + count; ++i) {
            REQUIRE(squares[i].page == 1);
            rows = std::max(rows, squares[i].y + squares[i].side);
            most = std::max(most, apart(page, squares[i], firstPage, first));
        }
        std::printf("  %u receivers on %u rows: a texel at most %.4f off the first's\n", count, rows, most);
        // Positions are interpolated over the page, so their last bits depend on the place; a texel may round to the next 8-bit level.
        CHECK(most < 1.5f / 255.0f);
    }
}

TEST("a baked light moved is baked again as a bake from nothing has it: what it shadowed before is lit") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const glm::vec3 across(10.0f, 100.0f, 10.0f);
    const Fixed tower{r.add(block(), "test:tower"), placed({0.0f, across.y / 2.0f, 0.0f}, across), true};
    const MeshHandle ground = r.add(plate(6.0f), "test:plate");
    // So far apart that each is a cell of its own.
    std::vector<Fixed> meshes{tower};
    const glm::vec2 stands[] = {{60.0f, 0.0f}, {120.0f, 0.0f}, {0.0f, 120.0f}, {0.0f, 260.0f}};
    for (const glm::vec2& at : stands) {
        meshes.push_back({ground, placed({at.x, 0.0f, at.y})});
    }
    const glm::vec3 low(0.0f, -100.0f, 275.0f), turned(275.0f, -100.0f, 0.0f);

    bake.bake(meshes, {sun(low), lamp({0.0f, 20.0f, 100.0f}, 60.0f)});
    const std::vector<LightData> moved{sun(turned), lamp({100.0f, 20.0f, 0.0f}, 60.0f)};
    bake.bake(meshes, moved);
    const Texels again = bake.page(0);
    bake.startOver();
    bake.bake(meshes, moved);
    const Texels whole = bake.page(0);
    size_t off = 0;
    for (size_t i = 0; i < whole.mask.size(); ++i) off += whole.mask[i] != again.mask[i];
    std::printf("  %zu of the page's values apart\n", off);
    CHECK(off == 0u);
    CHECK(whole.sky == again.sky);
}

TEST("a baked light moved as a whole bake runs is due its channel from the frame the bake ends: the set shown once nothing is pending is the one a bake from nothing makes") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const glm::vec3 across(10.0f, 100.0f, 10.0f);
    const Fixed tower{r.add(block(), "test:tower"), placed({0.0f, across.y / 2.0f, 0.0f}, across), true};
    const MeshHandle ground = r.add(plate(6.0f), "test:plate");
    std::vector<Fixed> meshes{tower};
    for (const glm::vec2& at : {glm::vec2(60.0f, 0.0f), glm::vec2(0.0f, 60.0f)}) {
        meshes.push_back({ground, placed({at.x, 0.0f, at.y})});
    }
    const LightData shining = sun({0.0f, -100.0f, 275.0f});
    // The tower shadows one ground from where the lamp stood, the other from where it moved to.
    const std::vector<LightData> moved{shining, lamp({-60.0f, 20.0f, 0.0f}, 150.0f)};

    // The lamp moves once the bake is planned and its units counted (a pending bake counts one), and rests long before the bake ends.
    bool relit = false;
    bake.bake(meshes, {shining, lamp({0.0f, 20.0f, -60.0f}, 150.0f)}, [&](const RenderReadiness& progress) {
        if (relit || progress.total <= 1) return;
        bake.relight(moved);
        relit = true;
    });
    REQUIRE(relit);
    const Texels shown = bake.page(0);
    bake.startOver();
    bake.bake(meshes, moved);
    const Texels whole = bake.page(0);
    size_t off = 0;
    for (size_t i = 0; i < whole.mask.size(); ++i) off += whole.mask[i] != shown.mask[i];
    std::printf("  %zu of the page's values apart\n", off);
    CHECK(off == 0u);
}

TEST("a baked lamp moved leaves the lightmaps' work at rest only once its channel shows it where it now stands") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const glm::vec3 across(10.0f, 100.0f, 10.0f);
    const Fixed tower{r.add(block(), "test:tower"), placed({0.0f, across.y / 2.0f, 0.0f}, across), true};
    const std::vector<Fixed> meshes{tower, {r.add(plate(6.0f), "test:plate"), placed({60.0f, 0.0f, 0.0f})}};
    const LightData stood = lamp({0.0f, 20.0f, 60.0f}, 150.0f);
    bake.bake(meshes, {stood});
    REQUIRE(bake.baker().resting());

    LightData moved = stood;
    moved.position = {60.0f, 20.0f, 0.0f};
    bool early = false;
    bake.bake(meshes, {moved}, [&](const RenderReadiness&) {
        const bool shown = bake.maps().channelOf(moved.entitySlot, GLLightmaps::shapeOf(moved)) >= 0;
        early = early || (bake.baker().resting() && !shown);
    });
    CHECK(!early);
    CHECK(bake.baker().resting());
}

TEST("a lightmap bake makes its pages' further levels from their first as a mipmap's are, each texel the mean of the four under it") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // A block over the ground: its shade's edges lie across the levels' texels.
    const Fixed ground{r.add(plate(6.0f), "test:plate")};
    const Fixed roof{r.add(block(), "test:roof"), placed({0.3f, 1.0f, 0.2f}), true};
    bake.bake({ground, roof}, {sun({0.3f, -1.0f, 0.2f})});
    const Texels first = bake.page(0, 0), next = bake.page(0, 1);
    REQUIRE(GLLightmaps::LEVELS == 2);
    // The most a texel of the next level is off the mean of the four under it, in quarter steps of its 8 bits, of @p channels a texel, and how many of the means are not all lit. In steps the mean of four is exact, as floats are not.
    const auto apart = [](const std::vector<float>& from, const std::vector<float>& to, uint32_t channels) {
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
    const auto [mask, maskShaded] = apart(first.mask, next.mask, 4);
    const auto [sky, skyShaded]   = apart(first.sky, next.sky, 1);
    std::printf("  next level off the mean by at most %d quarter steps in the mask (%zu shaded), %d in the sky (%zu)\n", mask, maskShaded, sky, skyShaded);
    CHECK(maskShaded > 0u);
    CHECK(skyShaded > 0u);
    CHECK(mask <= ONE);
    CHECK(sky <= ONE);
}

TEST("a lightmap bake draws each receiver into its own square whatever index the cull gives it as the bake runs") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const std::vector<Fixed> meshes = overTwoPages(r);
    bake.bake(meshes, {});
    const Texels still[] = {bake.page(0), bake.page(1)};
    bake.startOver();
    bake.trading(true);
    bake.bake(meshes, {});
    size_t off = 0;
    for (uint32_t page = 0; page < 2; ++page) {
        const Texels traded = bake.page(page);
        for (size_t i = 0; i < traded.mask.size(); ++i) off += still[page].mask[i] != traded.mask[i];
        for (size_t i = 0; i < traded.sky.size(); ++i) off += still[page].sky[i] != traded.sky[i];
    }
    std::printf("  %zu of the pages' values apart\n", off);
    CHECK(off == 0u);
}

TEST("a lightmap bake draws a receiver the cull moves to another index as the bake runs into its own square, the index it left keeping its columns") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // The first receiver goes up to a spare index, then down to another.
    const std::vector<Fixed> meshes = overTwoPages(r);
    bake.bake(meshes, {});
    const Texels still[] = {bake.page(0), bake.page(1)};
    bake.startOver();
    bake.moving(true);
    bake.bake(meshes, {});
    size_t off = 0;
    for (uint32_t page = 0; page < 2; ++page) {
        const Texels moved = bake.page(page);
        for (size_t i = 0; i < moved.mask.size(); ++i) off += still[page].mask[i] != moved.mask[i];
        for (size_t i = 0; i < moved.sky.size(); ++i) off += still[page].sky[i] != moved.sky[i];
    }
    std::printf("  %zu of the pages' values apart\n", off);
    CHECK(off == 0u);
}

TEST("a lightmap bake places again what the cull changed among the objects it has placed as it places the rest: once shown, each object reads its own square") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // A receiver first, then more objects than a frame's pieces place, so the trade comes between pieces.
    constexpr uint32_t MANY = 2 * LightmapBake::PIECES * GLHeldObjects::PIECE;
    std::vector<Fixed> meshes{{r.add(plate(6.0f), "test:plate")}};
    meshes.insert(meshes.end(), MANY, {r.add(block(), "test:block")});
    bake.tradingOnce(true);
    bake.bake(meshes, {});
    const std::vector<Square> squares = bake.squares();
    std::printf("  the receiver, traded to index 1, on page %d; index 0 on page %d\n", squares[1].page, squares[0].page);
    CHECK(squares[0].page == -1);
    CHECK(squares[1].page == 0);
}

TEST("a lightmap bake's draws write the places of the receivers they draw, whatever other objects the frame holds") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const Fixed ground{r.add(plate(6.0f), "test:plate")};
    const Fixed other{r.add(block(), "test:block")};
    const auto world = [&](size_t others) {
        std::vector<Fixed> meshes(others, other);
        meshes.push_back(ground);
        return meshes;
    };
    CHECK(bake.bindBytes(world(1), {1}) == GLLightmaps::ENTRY_BYTES);
    CHECK(bake.bindBytes(world(100), {100}) == GLLightmaps::ENTRY_BYTES);
}

TEST("a lightmap bake whose objects the cull lists whole every frame still ends: its places begun again are placed whole") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // More objects than a frame's pieces place.
    constexpr uint32_t MORE = (LightmapBake::PIECES + 1) * GLHeldObjects::PIECE + 1;
    std::vector<Fixed> meshes(MORE, {r.add(block(), "test:block")});
    meshes.push_back({r.add(plate(6.0f), "test:plate")});
    bake.relisting(true);
    const int frames = bake.bake(meshes, {});
    std::printf("  baked in %d frames\n", frames);
    CHECK(bake.squares().back().page == 0);
}

TEST("a lightmap bake's pages are the same whatever share of its pieces a frame gives: each its least, or more of its casters, receivers and whole bands of rows") {
    LightmapBake bake;
    const std::vector<Fixed> meshes = shaded(bake.resources());
    bake.bake(meshes, shadedLights());
    const Texels least = bake.page(0);
    bake.startOver();
    bake.wide(true);
    bake.bake(meshes, shadedLights());
    const Texels wide = bake.page(0);
    size_t off = 0;
    for (size_t i = 0; i < wide.mask.size(); ++i) off += wide.mask[i] != least.mask[i];
    for (size_t i = 0; i < wide.sky.size(); ++i) off += wide.sky[i] != least.sky[i];
    std::printf("  %zu of the page's values apart\n", off);
    CHECK(off == 0u);
}

TEST("a lightmap bake's progress counts its units as its pieces take them, never going back nor past its total: the last piece, the pages' last levels, ends it at its total, whatever share a frame gives") {
    LightmapBake bake;
    const std::vector<Fixed> meshes = shaded(bake.resources());
    for (const bool wide : {false, true}) {
        bake.startOver();
        bake.wide(wide);
        bake.bake(meshes, shadedLights());
        const auto [begun, units] = bake.ending();
        std::printf("  %s: the last piece began at %u of %u and took %llu\n", wide ? "wide" : "least", begun.done, begun.total, static_cast<unsigned long long>(units));
        CHECK(begun.total > 1u);
        CHECK(begun.done + units == begun.total);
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

TEST("a fixed caster spawned once a lightmap bake has indexed the fixed world, the only one over its receiver, is left out of that bake and shades the receiver in the next") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const std::vector<Fixed> ground{{r.add(plate(6.0f), "test:plate")}};
    std::vector<Fixed> roofed = ground;
    roofed.push_back({r.add(block(), "test:roof"), placed({0.0f, 2.0f, 0.0f}, {8.0f, 0.4f, 8.0f}), true});
    const std::vector<LightData> lights{sun({0.0f, -1.0f, 0.0f})};
    bake.give(ground, lights);
    bake.layOut(LightmapBake::INDEXED);
    bake.give(roofed, lights);
    constexpr int MOST = 10000;
    for (int frame = 0; !bake.maps().any(); ++frame) {
        REQUIRE(frame < MOST);
        bake.frame();
    }
    // Pages open lit.
    CHECK(darkest(bake.page(0), bake.squares()[0])[0] == 1.0f);

    bake.bake(roofed, lights);
    CHECK(darkest(bake.page(0), bake.squares()[0])[0] == 0.0f);
}

TEST("a lightmap bake takes its plan's PLAN_PARTS parts a piece each") {
    LightmapBake bake;
    bake.bake(shaded(bake.resources()), shadedLights());
    CHECK(bake.baker().plannedParts() == GLLightmapBaker::PLAN_PARTS);
    CHECK(bake.mostPlanned() == 1u);
}

TEST("baked lamps that never meet share a channel: each of ten rooms is baked by its own lamp and no other") {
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
    bake.bake(meshes, lamps);
    const Texels page = bake.page(0);
    const std::vector<Square> squares = bake.squares();
    const std::array<float, 5> least = darkest(page, squares[0]);
    CHECK(least[0] == 0.0f);
    // The lamps' channel alike in each room, the others lit; the sky is each cell's own.
    float most = 0.0f, others = 1.0f;
    for (uint32_t room = 0; room < ROOMS; ++room) {
        CHECK(bake.maps().channelOf(lamps[room].entitySlot, GLLightmaps::shapeOf(lamps[room])) == 0);
        const Square& here = squares[2 * room];
        for (uint32_t y = 0; y < here.side; ++y) {
            for (uint32_t x = 0; x < here.side; ++x) {
                const size_t at = size_t(here.y + y) * PAGE + here.x + x;
                most = std::max(most, std::abs(page.mask[at * 4] - page.mask[(size_t(squares[0].y + y) * PAGE + squares[0].x + x) * 4]));
                for (size_t c = 1; c < 4; ++c) others = std::min(others, page.mask[at * 4 + c]);
            }
        }
    }
    std::printf("  a texel at most %.4f off the first room's\n", most);
    CHECK(most < 1.5f / 255.0f);
    CHECK(others == 1.0f);
}

TEST_WITH_INFO_LOG("a baked light that meets one in each channel is lit live and named once, and takes the channel one of them leaves") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const std::vector<Fixed> meshes = shaded(r);
    std::vector<LightData> lamps;
    for (uint32_t i = 0; i < 5; ++i) lamps.push_back(lamp({static_cast<float>(i) - 2.0f, 4.0f, -1.0f}, 12.0f, 2 + i));
    const auto channel = [&](uint32_t i) { return bake.maps().channelOf(lamps[i].entitySlot, GLLightmaps::shapeOf(lamps[i])); };
    bake.bake(meshes, lamps);
    for (int frame = 0; frame < 2 * LightmapBake::REST; ++frame) bake.frame();
    for (uint32_t i = 0; i < 4; ++i) CHECK(channel(i) == static_cast<int>(i));
    CHECK(channel(4) == -1);
    CHECK(bake.baker().resting());
    CHECK(countInLog("is lit live") == 1);
    CHECK(countInLog("The baked light of entity 6 ") == 1);

    std::vector<LightData> left = lamps;
    left.erase(left.begin() + 1);
    bake.bake(meshes, left);
    CHECK(channel(4) == 1);
    CHECK(channel(0) == 0);
}

TEST("a lamp moved bakes the lamps that share its channel again with it, and nothing of the sky or another channel") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const MeshHandle ground = r.add(plate(6.0f), "test:plate"), shelf = r.add(block(), "test:shelf");
    std::vector<Fixed> meshes;
    for (const float x : {0.0f, 12.0f}) {
        meshes.push_back({ground, placed({x, 0.0f, 0.0f})});
        meshes.push_back({shelf, placed({x + 0.5f, 1.0f, 0.25f}, {1.0f, 0.1f, 1.5f}), true});
    }
    const LightData shining = sun({0.6f, -1.0f, 0.2f});
    uint32_t whole = 0, again = 0;
    bake.bake(meshes, {shining, lamp({0.0f, 3.0f, 0.0f}, 5.0f, 2), lamp({12.0f, 3.0f, 0.0f}, 5.0f, 3)}, [&](const RenderReadiness& left) {
        whole = std::max(whole, left.total);
    });
    const std::vector<LightData> moved{shining, lamp({1.0f, 3.0f, 0.5f}, 5.0f, 2), lamp({12.0f, 3.0f, 0.0f}, 5.0f, 3)};
    bake.bake(meshes, moved, [&](const RenderReadiness& left) { again = std::max(again, left.total); });
    const Texels shown = bake.page(0);
    std::printf("  %u units, the whole bake's %u\n", again, whole);
    // Only the two lamps' maps and rows are baked again, not the sun's or the sky's.
    CHECK(4 * again < whole);

    bake.startOver();
    bake.bake(meshes, moved);
    const Texels fresh = bake.page(0);
    CHECK(shown.mask == fresh.mask);
    CHECK(shown.sky == fresh.sky);

    // Nothing of the sun's channel: in a world with no sun the lamps' bake takes as many units.
    uint32_t sunless = 0;
    bake.startOver();
    bake.bake(meshes, {lamp({0.0f, 3.0f, 0.0f}, 5.0f, 2), moved[2]});
    bake.bake(meshes, {moved[1], moved[2]}, [&](const RenderReadiness& left) { sunless = std::max(sunless, left.total); });
    CHECK(sunless == again);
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

TEST_WITH_INFO_LOG("the scene's detail is the texels a meter takes, halved until the pages hold what the world asks for, and said so") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const std::vector<Fixed> one{{r.add(plate(8.0f), "test:plate")}};
    const auto inner = [&] { return bake.squares()[0].side - 2 * GLLightmapBaker::GUTTER; };
    bake.bake(one, {});
    CHECK(inner() == 64u);
    bake.detail(4.0f);
    bake.bake(one, {});
    CHECK(inner() == 32u);
    // Out of its range, as a file may say it.
    bake.detail(0.0f);
    bake.bake(one, {});
    CHECK(inner() == static_cast<uint32_t>(8.0f * BakedLightSettings::LEAST_DETAIL));
    bake.detail(1e9f);
    bake.bake(one, {});
    CHECK(inner() == static_cast<uint32_t>(8.0f * BakedLightSettings::MOST_DETAIL));
    CHECK(countInLog("texels a meter, not") == 0);

    // Each over half a page, so a page each: one more than an array holds, though their texels fit its layers. The plan's layout judges it, before any page is made.
    bake.detail(DETAIL);
    bake.startOver();
    bake.give(std::vector<Fixed>(GLTexturePages::MOST_LAYERS + 1, {r.add(plate(255.0f), "test:wide")}), {});
    bake.layOut();
    CHECK(bake.baker().detail() == 0.5f * DETAIL);
    CHECK(countInLog("texels a meter, not") == 1);
}

TEST_WITH_INFO_LOG("receivers past an array's layers at the least detail are lit live, and said so") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    // A page each at the least detail, the most they take at the scene's.
    bake.give(std::vector<Fixed>(GLTexturePages::MOST_LAYERS + 1, {r.add(plate(1100.0f), "test:wide")}), {});
    bake.layOut();
    CHECK(bake.baker().detail() == BakedLightSettings::LEAST_DETAIL);
    CHECK(countInLog("texels a meter, not") == 1);
    CHECK(countInLog("1 receiver(s) take no baked light") == 1);
}

TEST_WITH_INFO_LOG("a mesh takes the texels that keep its lightmap's charts apart, and one whose charts no page holds is lit live and named once") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    constexpr uint32_t LEAST = 128;
    MeshAsset crowded = plate(1.0f), impossible = plate(1.0f);
    crowded.lightmapSide    = LEAST * MeshAsset::LIGHTMAP_PACK_PADDING;
    crowded.chartsOf        = "test:crowded";
    impossible.lightmapSide = PAGE * MeshAsset::LIGHTMAP_PACK_PADDING;
    impossible.chartsOf     = "test:impossible";
    const Fixed none{r.add(std::move(impossible), "test:impossible")};
    bake.bake({{r.add(std::move(crowded), "test:crowded")}, none, none}, {});
    const std::vector<Square> squares = bake.squares();
    CHECK(squares[0].side == LEAST + 2 * GLLightmapBaker::GUTTER);
    CHECK(squares[1].page == -1);
    CHECK(countInLog("takes no baked light") == 1);
    CHECK(countInLog("'test:impossible' takes no baked light") == 1);
}

TEST("a roof's penumbra on the ground is as wide as the sun's size makes it from ten meters up and from two hundred") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const MeshHandle ground = r.add(plate(40.0f), "test:plate"), roof = r.add(block(), "test:roof");
    LightData shining = sun({0.0f, -1.0f, 0.0f});
    shining.sourceRadius = 0.05f;
    for (const float height : {10.0f, 200.0f}) {
        // Its edge is over the plate's middle.
        bake.bake({{ground}, {roof, placed({50.0f, height, 0.0f}, {100.0f, 0.01f, 100.0f}), true}}, {shining});
        const Square square = bake.squares()[0];
        const Texels page = bake.page(0);
        const float reach = height * std::tan(shining.sourceRadius);
        const uint32_t row = square.y + square.side / 2;
        float most = 0.0f;
        for (uint32_t i = GLLightmapBaker::GUTTER; i < square.side - GLLightmapBaker::GUTTER; ++i) {
            const float x = (static_cast<float>(i - GLLightmapBaker::GUTTER) + 0.5f) / DETAIL - 20.0f;
            // The share of the sun's disk on the open side of the edge.
            const float s    = glm::clamp(x / reach, -1.0f, 1.0f);
            const float open = 0.5f - (std::asin(s) + s * std::sqrt(1.0f - s * s)) / glm::pi<float>();
            most = std::max(most, std::abs(page.mask[(size_t(row) * PAGE + square.x + i) * 4] - open));
        }
        // An edge a texel off where the share changes fastest, plus the filter's error; the maps are twice as fine as the receivers.
        const float texel  = 2.0f / (glm::pi<float>() * reach * DETAIL);
        const float filter = filterOff(2.0f * reach * DETAIL);
        std::printf("  from %.0f m: at most %.3f off the disk's share, a texel's worth %.3f, the filter's %.3f\n", height, most, texel, filter);
        CHECK(most < texel + filter);
    }
}

TEST("a sun of no size bakes the shade of a roof that stands above its cell") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    LightData shining  = sun({0.0f, -1.0f, 0.0f});
    shining.sourceRadius = 0.0f;
    const Fixed roof{r.add(block(), "test:roof"), placed({0.0f, 10.0f, 0.0f}, {4.0f, 0.2f, 4.0f}), true};
    bake.bake({{r.add(plate(20.0f), "test:plate")}, roof}, {shining});
    const Texels page   = bake.page(0);
    const Square square = bake.squares()[0];
    const auto litAt = [&](uint32_t at) { return page.mask[(size_t(square.y + at) * PAGE + square.x + at) * 4]; };
    CHECK(litAt(square.side / 2) == 0.0f);
    CHECK(litAt(square.side / 8) == 1.0f);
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

TEST("a railing two hundred meters up shades the ground under it by the share of the sun's disk it hides, a thin caster that the search finds however wide the penumbra") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    LightData shining  = sun({0.0f, -1.0f, 0.0f});
    shining.sourceRadius = 0.005f;
    constexpr float UP = 200.0f, WIDE = 0.2f;
    bake.bake({{r.add(plate(40.0f), "test:plate")}, {r.add(block(), "test:railing"), placed({0.0f, UP, 0.0f}, {WIDE, WIDE, 100.0f}), true}}, {shining});
    const Square square = bake.squares()[0];
    const Texels page   = bake.page(0);
    const float reach   = UP * std::tan(shining.sourceRadius);
    // The share of the sun's disk short of @p t across it.
    const auto shortOf = [&](float t) {
        const float s = glm::clamp(t / reach, -1.0f, 1.0f);
        return 0.5f + (std::asin(s) + s * std::sqrt(1.0f - s * s)) / glm::pi<float>();
    };
    const auto litAt = [&](float x) { return 1.0f - (shortOf(x + 0.5f * WIDE) - shortOf(x - 0.5f * WIDE)); };
    const uint32_t row = square.y + square.side / 2;
    float most = 0.0f, step = 0.0f;
    for (uint32_t i = GLLightmapBaker::GUTTER; i < square.side - GLLightmapBaker::GUTTER; ++i) {
        const float x = (static_cast<float>(i - GLLightmapBaker::GUTTER) + 0.5f) / DETAIL - 20.0f;
        most = std::max(most, std::abs(page.mask[(size_t(row) * PAGE + square.x + i) * 4] - litAt(x)));
        step = std::max(step, std::abs(litAt(x + 1.0f / DETAIL) - litAt(x)));
    }
    // A texel's worth where the share changes fastest, and what the filter counts off it at each of the railing's two edges.
    const float bound  = step + 2.0f * filterOff(2.0f * reach * DETAIL);
    const float middle = 1.0f - litAt(0.0f);
    std::printf("  its penumbra %.0f map texels across; at most %.3f off the disk's share, of %.3f allowed; it hides %.3f under its middle\n", reach * 4.0f * DETAIL, most, bound, middle);
    // A railing missed would be off by all it hides.
    REQUIRE(bound < middle);
    CHECK(most < bound);
}

TEST("a capture's change of shade rests CAPTURE_REST watched whole from the frame its light is current again, what it saw before the light differed not counted") {
    LightmapBake bake;
    ResourceManager& r = bake.resources();
    const MeshHandle ground = r.add(plate(6.0f), "test:plate"), roof = r.add(block(), "test:roof");
    const Math::AABB box{glm::vec3(-3.0f, 0.0f, -3.0f), glm::vec3(3.0f, 2.0f, 3.0f)};
    const LightData shining = sun({0.0f, -1.0f, 0.0f});
    FollowedLight followed;
    // A frame with the roof at @p x and the lamp at @p lampX, the capture made in it if @p made. Returns whether its light is then current.
    const auto watch = [&](float x, float lampX, bool made = false) {
        bake.give({{ground}, {roof, placed({x, 4.0f, 0.0f}), true}}, {shining, lamp({lampX, 3.0f, 0.0f}, 5.0f)});
        bool current = false;
        bake.frame([&](const GLBakeFrame& frame) {
            followed.follow(frame, {}, box);
            if (made) followed.setLitBy(lightOver(frame, {}, box));
            current = followed.isCurrent();
        });
        return current;
    };
    watch(0.0f, 0.0f, true);
    for (int frame = 0; frame < LightmapBake::REST; ++frame) REQUIRE(watch(0.0f, 0.0f));
    // The roof moves and is half rested when the lamp moves, and it moves again as the capture of the lamp is made.
    for (int frame = 0; frame < LightmapBake::REST / 2; ++frame) REQUIRE(watch(1.0f, 0.0f));
    watch(2.0f, 1.0f, true);
    // Back where it was half rested: a whole rest again.
    for (int frame = 0; frame < LightmapBake::REST; ++frame) CHECK(watch(1.0f, 1.0f));
    CHECK(!watch(1.0f, 1.0f));
}
