// The lightmap sets: how long one let go of lives, which objects read them, and how their places are sent up a piece at a time.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"
#include "storage/gl_held_objects.h"
#include "storage/light/gl_lightmaps.h"
#include "core/frame/render_objects.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// A frame as the backend's: of play, or hidden by the loading screen.
void frame(GLLightmaps& maps, Vkm::OpenGL::StreamRing& ring, GLSpentTextures& spent, bool covered = false) {
    maps.beginFrame(covered, ring, spent);
    if (spent.next()) spent.run(UINT64_MAX);
    ring.endFrame();
    spent.endFrame();
}

constexpr uint32_t PIECE = GLHeldObjects::PIECE;

// Three pieces, the last one short.
constexpr uint32_t PIECES = 3;
constexpr uint32_t PLACES = PIECES * PIECE - 5;

const glm::mat4 ELSEWHERE = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 9.0f, 0.0f));  ///< Not where any object was baked.

// Where a bake puts @p count objects. All are on its first page, and the offset of each is its index.
GLLightmaps::Places bakedPlaces(uint32_t count) {
    GLLightmaps::Places places;
    for (uint32_t o = 0; o < count; ++o) {
        GLLightmaps::ObjectLightmap& place = places[o + 1].lightmap;
        place.page.x        = 0;
        place.scaleOffset.z = static_cast<float>(o);
    }
    return places;
}

GLuint boundPlaces(const GLLightmaps& maps) {
    maps.bindObjects();
    GLint buffer = 0;
    const GLuint point = GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, point, &buffer);
    return static_cast<GLuint>(buffer);
}

// One lives at a time.
class Copied {
    public:
        explicit Copied(GLuint kept) {
            s_kept   = kept;
            s_bytes  = 0;
            s_copies = 0;
            s_copy   = std::exchange(glad_glCopyNamedBufferSubData, copy);
        }

        ~Copied() { glad_glCopyNamedBufferSubData = s_copy; }

        Copied(const Copied& other) = delete;
        Copied& operator=(const Copied& other) = delete;

        Copied(Copied && other) = delete;
        Copied& operator=(Copied && other) = delete;

    public:
        uint32_t bytes() const { return s_bytes; }
        uint32_t copies() const { return s_copies; }

    private:
        static void GLAPIENTRY copy(
            GLuint read,
            GLuint write,
            GLintptr readOffset,
            GLintptr writeOffset,
            GLsizeiptr size
        ) {
            if (read != s_kept) {
                s_bytes += static_cast<uint32_t>(size);
                ++s_copies;
            }
            s_copy(read, write, readOffset, writeOffset, size);
        }

    private:
        inline static PFNGLCOPYNAMEDBUFFERSUBDATAPROC s_copy   = nullptr;
        inline static GLuint                          s_kept   = 0;
        inline static uint32_t                        s_bytes  = 0;
        inline static uint32_t                        s_copies = 0;
};

// A world of fixed objects that each draw the sphere. It was baked and has started over, so it still has its lightmaps, and no object is placed in them yet.
struct BakedWorld : Stage {
    GLLightmaps             maps;
    Vkm::OpenGL::StreamRing ring;
    RenderObjects           objects;

    explicit BakedWorld(uint32_t count) {
        for (uint32_t o = 0; o < count; ++o) spawn(o + 1);
        objects.serial = 1;
        maps.beginBake(objects, mirror, bakedPlaces(count), 1, {});
        maps.finishBake(ring, spent);
        // A frame that stands them elsewhere, so that only an entry sent since holds an object's place.
        for (uint32_t o = 0; o < count; ++o) objects.models[o] = ELSEWHERE;
        ++objects.serial;
        objects.allChanged = true;
        prepare();
        ring.endFrame();
        for (uint32_t o = 0; o < count; ++o) objects.models[o] = glm::mat4(1.0f);
        ++objects.serial;
        objects.allChanged = true;
        maps.arrive();
    }

    void spawn(uint64_t key) {
        ObjectDraw draw;
        draw.mesh  = shapes.sphere;
        draw.fixed = true;
        objects.draws.push_back(draw);
        objects.models.push_back(glm::mat4(1.0f));
        objects.keys.push_back(key);
        objects.bases.push_back(shapes.sphere);
    }

    // They are fixed, so RenderObjects::remade lists them too.
    void change(std::vector<uint32_t> which) {
        objects.changed = which;
        objects.remade  = std::move(which);
    }

    void next() {
        ++objects.serial;
        objects.allChanged = false;
        change({});
    }

    void resize(uint32_t count) {
        objects.draws.resize(count);
        objects.models.resize(count);
        objects.keys.resize(count);
        objects.bases.resize(count);
    }

    void prepare(bool paced = false) { maps.prepare(objects, mirror, ring, paced); }

    uint32_t placeBaking(uint32_t most) { return maps.placeBaking(objects, mirror, most); }

    // Runs a frame that the loading screen hides, and returns how many objects it placed.
    uint32_t covered() {
        prepare(true);
        const uint32_t placed = maps.placeShown(objects, mirror, ring);
        ring.endFrame();
        next();
        return placed;
    }

    // Runs a frame of play, and returns how many bytes of places it sent up.
    uint32_t played() {
        const Copied copied(boundPlaces(maps));
        prepare();
        ring.endFrame();
        next();
        return copied.bytes();
    }

    // Whether each object of @p moved reads no place, and every other one the place it was baked in.
    bool placesAsBaked(const std::vector<uint32_t>& moved) const {
        std::vector<GLLightmaps::ObjectLightmap> entries(objects.draws.size());
        glGetNamedBufferSubData(
            boundPlaces(maps),
            0,
            static_cast<GLsizeiptr>(entries.size() * sizeof(GLLightmaps::ObjectLightmap)),
            entries.data()
        );
        for (uint32_t o = 0; o < entries.size(); ++o) {
            const bool none = std::find(moved.begin(), moved.end(), o) != moved.end();
            const bool kept = entries[o].page.x == 0 && entries[o].scaleOffset.z == static_cast<float>(o);
            if (none ? entries[o].page.x != -1 : !kept) return false;
        }
        return true;
    }
};

// One lives at a time.
class Opened {
    public:
        Opened() {
            s_createTextures = std::exchange(glad_glCreateTextures, createTextures);
            s_clearColor     = std::exchange(glad_glClearNamedFramebufferfv, clearColor);
            s_copyImage      = std::exchange(glad_glCopyImageSubData, copyImage);
        }

        ~Opened() {
            glad_glCreateTextures          = s_createTextures;
            glad_glClearNamedFramebufferfv = s_clearColor;
            glad_glCopyImageSubData        = s_copyImage;
            s_watching                     = false;
            s_made.clear();
            s_cleared.clear();
            s_copied    = 0;
            s_uncleared = 0;
        }

        Opened(const Opened& other) = delete;
        Opened& operator=(const Opened& other) = delete;

        Opened(Opened && other) = delete;
        Opened& operator=(Opened && other) = delete;

    public:
        void watch() { s_watching = true; }

        uint32_t copied() const { return s_copied; }
        uint32_t uncleared() const { return s_uncleared; }

    private:
        using Layer = std::tuple<GLuint, GLint, GLint>;  // Texture, level, layer; -1 for every layer.

        static void GLAPIENTRY createTextures(GLenum target, GLsizei count, GLuint* textures) {
            s_createTextures(target, count, textures);
            if (!s_watching) return;
            for (GLsizei t = 0; t < count; ++t) {
                s_made.insert(textures[t]);
                // A reused name is a new texture that nothing has written.
                for (auto it = s_cleared.begin(); it != s_cleared.end();) {
                    it = std::get<0>(*it) == textures[t] ? s_cleared.erase(it) : std::next(it);
                }
            }
        }

        static void GLAPIENTRY clearColor(GLuint framebuffer, GLenum buffer, GLint drawBuffer, const GLfloat* value) {
            if (s_watching && framebuffer != 0 && buffer == GL_COLOR) noteCleared(framebuffer, drawBuffer);
            s_clearColor(framebuffer, buffer, drawBuffer, value);
        }

        static void GLAPIENTRY copyImage(
            GLuint source, GLenum sourceTarget, GLint sourceLevel, GLint sourceX, GLint sourceY, GLint sourceZ,
            GLuint target, GLenum targetKind, GLint level, GLint x, GLint y, GLint z,
            GLsizei width, GLsizei height, GLsizei depth
        ) {
            if (s_watching && s_made.count(target) > 0) {
                for (GLint layer = z; layer < z + depth; ++layer) {
                    ++s_copied;
                    const bool cleared = s_cleared.count({target, level, -1}) > 0 || s_cleared.count({target, level, layer}) > 0;
                    if (!cleared) ++s_uncleared;
                }
            }
            s_copyImage(
                source, sourceTarget, sourceLevel, sourceX, sourceY, sourceZ,
                target, targetKind, level, x, y, z,
                width, height, depth
            );
        }

        static void noteCleared(GLuint framebuffer, GLint drawBuffer) {
            const auto buffer = static_cast<GLuint>(drawBuffer);
            std::array<GLboolean, 4> mask{};
            glGetBooleani_v(GL_COLOR_WRITEMASK, buffer, mask.data());
            const bool every = mask[0] && mask[1] && mask[2] && mask[3];
            if (!every || glIsEnabledi(GL_SCISSOR_TEST, buffer)) return;
            GLint bound = 0;
            GLint point = GL_NONE;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &bound);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
            glGetIntegerv(GL_DRAW_BUFFER0 + buffer, &point);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(bound));
            if (point == GL_NONE) return;
            const auto attached = [&](GLenum name) {
                GLint value = 0;
                glGetNamedFramebufferAttachmentParameteriv(framebuffer, static_cast<GLenum>(point), name, &value);
                return value;
            };
            if (attached(GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) != GL_TEXTURE) return;
            const auto texture = static_cast<GLuint>(attached(GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME));
            if (s_made.count(texture) == 0) return;
            const GLint level  = attached(GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL);
            const bool layered = attached(GL_FRAMEBUFFER_ATTACHMENT_LAYERED) == GL_TRUE;
            s_cleared.insert({texture, level, layered ? -1 : attached(GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LAYER)});
        }

    private:
        inline static PFNGLCREATETEXTURESPROC          s_createTextures = nullptr;
        inline static PFNGLCLEARNAMEDFRAMEBUFFERFVPROC s_clearColor     = nullptr;
        inline static PFNGLCOPYIMAGESUBDATAPROC        s_copyImage      = nullptr;

        inline static bool             s_watching  = false;
        inline static std::set<GLuint> s_made;
        inline static std::set<Layer>  s_cleared;
        inline static uint32_t         s_copied    = 0;
        inline static uint32_t         s_uncleared = 0;
};

} // namespace

TEST("a lightmap set let go of is kept its frames, though another is let go of within them") {
    Stage stage;
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const RenderObjects objects;

    // A bake shown lets go of the set of no page, and a second one of the first.
    maps.beginBake(objects, stage.mirror, {}, 1, {});
    const GLuint first = maps.bakingPages().id();
    maps.finishBake(ring, stage.spent);
    maps.beginBake(objects, stage.mirror, {}, 1, {});
    maps.finishBake(ring, stage.spent);

    // A third dropped a frame later: the first still has its frames to run.
    frame(maps, ring, stage.spent);
    maps.beginBake(objects, stage.mirror, {}, 1, {});
    const GLuint dropped = maps.bakingPages().id();
    maps.dropBake(ring, stage.spent);
    CHECK(stage.spent.count() == 6u);
    for (uint32_t frames = 1; frames < RETIRE_FRAMES; ++frames) frame(maps, ring, stage.spent);
    CHECK(glIsTexture(first) == GL_TRUE);
    // A texture a frame: the set of no page's two, then the first's pages.
    for (int freed = 0; freed < 3; ++freed) frame(maps, ring, stage.spent);
    CHECK(glIsTexture(first) == GL_FALSE);
    CHECK(glIsTexture(dropped) == GL_TRUE);
    for (int freed = 0; freed < 3; ++freed) frame(maps, ring, stage.spent);
    CHECK(glIsTexture(dropped) == GL_FALSE);
    CHECK(stage.spent.count() == 0u);
    CHECK(glIsTexture(maps.shownPages().id()) == GL_TRUE);
}

TEST("a replaced world's lightmaps are let go of, and kept while the world loads and while frames in flight draw with them") {
    Stage stage;
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const RenderObjects objects;

    maps.beginBake(objects, stage.mirror, {}, 1, {});
    const GLuint shown = maps.bakingPages().id();
    maps.finishBake(ring, stage.spent);
    maps.beginBake(objects, stage.mirror, {}, 1, {});
    const GLuint baking = maps.bakingPages().id();

    maps.clear();
    CHECK(!maps.baking());
    CHECK(!maps.any());

    // The new world loading: only the set of no page, let go of before, is freed.
    for (uint32_t frames = 0; frames < 4 * RETIRE_FRAMES; ++frames) frame(maps, ring, stage.spent, true);
    CHECK(stage.spent.count() == 0u);
    CHECK(glIsTexture(shown) == GL_TRUE);
    CHECK(glIsTexture(baking) == GL_TRUE);

    // In play they go a texture a frame, once no frame in flight reads them.
    for (uint32_t frames = 0; frames < RETIRE_FRAMES; ++frames) frame(maps, ring, stage.spent);
    CHECK(stage.spent.count() == 4u);
    CHECK(glIsTexture(shown) == GL_TRUE);
    for (int freed = 0; freed < 4; ++freed) frame(maps, ring, stage.spent);
    CHECK(stage.spent.count() == 0u);
    CHECK(glIsTexture(shown) == GL_FALSE);
    CHECK(glIsTexture(baking) == GL_FALSE);
}

TEST("a fixed object drawing a level reads the lightmap of the mesh it was given, and one drawing a mesh unwrapped on its own does not") {
    BakedWorld world(3);
    // A level has the charts of the mesh it was made from. One unwrapped on its own has others.
    MeshAsset level = engineShape(EngineShapes::SPHERE);
    REQUIRE(!level.chartsOf.empty());
    MeshAsset alone = level;
    alone.chartsOf              = "test:alone";
    world.objects.draws[1].mesh = world.resources.add(std::move(level), "test:sphere:lod1");
    world.objects.draws[2].mesh = world.resources.add(std::move(alone), "test:alone");
    raise(world.mirror, world.resources);

    world.played();
    CHECK(world.placesAsBaked({2}));
}

TEST("a lightmap set of no page places no object, as no draw reads one: what it binds is its one entry of none") {
    Stage stage;
    GLLightmaps maps;

    // Fixed objects of a world with no bake.
    RenderObjects objects;
    for (uint32_t o = 0; o < 3; ++o) {
        ObjectDraw draw;
        draw.fixed = true;
        objects.draws.push_back(draw);
        objects.models.push_back(glm::mat4(1.0f));
        objects.keys.push_back(o + 1);
        objects.bases.push_back(MeshHandle{});
    }
    objects.allChanged = true;
    Vkm::OpenGL::StreamRing ring;
    maps.prepare(objects, stage.mirror, ring);
    maps.bindObjects();

    GLint64 bytes = 0;
    glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_SIZE, GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP, &bytes);
    REQUIRE(!maps.any());
    CHECK(bytes == static_cast<GLint64>(sizeof(GLLightmaps::ObjectLightmap)));
}

TEST("a baked world started over behind the loading screen has its objects placed in its lightmaps and their entries sent up a piece at a time, each a unit done of those the set needs, and is placed once every one is") {
    BakedWorld world(PLACES);

    bool counted = true;  // Each piece named, then counted done, and only its entries sent up.
    for (uint32_t piece = 0; piece < PIECES; ++piece) {
        world.prepare(true);
        const uint32_t placed  = piece * PIECE;
        const uint32_t lacking = std::min(PLACES - placed, PIECE);
        counted = counted && world.maps.written().done() == placed && world.maps.written().piece() == lacking;
        const Copied copied(boundPlaces(world.maps));
        counted = counted && world.covered() == lacking;
        counted = counted && copied.bytes() == lacking * GLLightmaps::ENTRY_BYTES;
    }
    CHECK(counted);
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({}));
}

TEST("a baked world's places made a piece at a time are its objects' as they are in the end, though some placed and some not yet are moved, removed, spawned or put in a gap meanwhile") {
    constexpr uint32_t WORLD = 5 * PIECE - 5;
    // One placed by the first piece, and one by the last.
    constexpr uint32_t EARLY = 5;
    constexpr uint32_t LATE  = 4 * PIECE + 5;
    BakedWorld world(WORLD);
    world.covered();

    world.objects.models[EARLY] = ELSEWHERE;
    world.objects.models[LATE]  = ELSEWHERE;
    world.change({EARLY, LATE});
    world.covered();

    // Two the bake never placed spawned, then the one after each removed: the cull moves the spawned ones into the gaps.
    world.spawn(WORLD + 1);
    world.spawn(WORLD + 2);
    world.change({WORLD, WORLD + 1});
    world.covered();
    world.objects.keys[EARLY + 1] = WORLD + 2;
    world.objects.keys[LATE + 1]  = WORLD + 1;
    world.resize(WORLD);
    world.change({EARLY + 1, LATE + 1});
    world.covered();
    REQUIRE(world.maps.written().done() == 4 * PIECE);

    // The last removed, which no change names, then spawned again.
    world.resize(WORLD - 1);
    world.covered();
    CHECK(world.maps.written().isComplete());
    world.spawn(WORLD);
    world.change({WORLD - 1});
    CHECK(world.covered() == 1u);
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({EARLY, LATE, EARLY + 1, LATE + 1}));

    // All but the first few removed, then a crowd spawned: placed a piece at a time, and complete once the unplaced are removed.
    world.resize(EARLY);
    world.covered();
    CHECK(world.maps.written().isComplete());
    std::vector<uint32_t> crowd;
    for (uint32_t o = EARLY; o < WORLD; ++o) {
        world.spawn(o + 1);
        crowd.push_back(o);
    }
    world.change(std::move(crowd));
    CHECK(world.covered() == PIECE);
    CHECK(!world.maps.written().isComplete());
    world.resize(PIECE);
    world.covered();
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({}));
}

TEST("a baked world started over again while its places are made a piece at a time has them made so anew, none at once") {
    BakedWorld world(PLACES);
    world.covered();
    REQUIRE(world.maps.written().done() == PIECE);

    // The same world again, its lightmaps kept.
    world.maps.arrive();
    CHECK(!world.maps.written().isComplete());
    CHECK(world.maps.written().piece() == 0u);
    world.objects.allChanged = true;
    CHECK(world.covered() == PIECE);
    CHECK(world.maps.written().done() == PIECE);
    CHECK(world.maps.written().isFirstFill());
    while (world.covered() > 0) {}
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({}));
}

TEST("a bake's set under way as its world starts over has its objects placed anew a piece at a time, none at once") {
    BakedWorld world(PLACES);
    // Some of its objects placed as the world starts over, then every one.
    for (const uint32_t placed : {PIECE, PLACES}) {
        world.maps.beginBake(world.objects, world.mirror, {}, 1, {});
        world.placeBaking(placed);
        REQUIRE(world.maps.bakePlacedCount() == placed);
        world.maps.arrive();
        ++world.objects.serial;
        world.objects.allChanged = true;
        // The frame that prepares the shown set leaves the bake to place its objects anew.
        world.prepare(true);
        CHECK(world.maps.placing());
        CHECK(world.maps.bakePlacedCount() == 0u);
        world.placeBaking(PIECE);
        CHECK(world.maps.bakePlacedCount() == PIECE);
        while (world.placeBaking(PIECE) > 0) {}
        CHECK(world.maps.bakePlacedCount() == PLACES);
        world.maps.dropBake(world.ring, world.spent);
    }
}

TEST("a bake's set whose objects are all placed follows the frames until it is shown, and lacks none then") {
    BakedWorld world(8);
    world.maps.beginBake(world.objects, world.mirror, {}, 1, {});
    REQUIRE(world.placeBaking(PIECE) == 8u);
    for (int frame = 0; frame < 2; ++frame) world.played();
    world.prepare();
    world.maps.finishBake(world.ring, world.spent);
    CHECK(world.maps.written().isCompleteFor(world.objects));
}

TEST("a bake's set half placed goes on from where it was, a piece at a time, after frames whose bakes wait, as for an asset to go up") {
    BakedWorld world(PLACES);
    world.played();
    world.prepare();
    world.maps.beginBake(world.objects, world.mirror, bakedPlaces(PLACES), 1, {});
    REQUIRE(world.placeBaking(PIECE) == PIECE);
    world.next();

    // One already placed moved, in frames that place no more.
    world.objects.models[5] = ELSEWHERE;
    world.change({5});
    for (int frame = 0; frame < 3; ++frame) {
        world.played();
        CHECK(world.maps.bakePlacedCount() == PIECE);
    }
    world.prepare();
    CHECK(world.placeBaking(PIECE) == PIECE);
    while (world.placeBaking(PIECE) > 0) {}
    world.maps.finishBake(world.ring, world.spent);
    CHECK(world.maps.written().isCompleteFor(world.objects));
    CHECK(world.placesAsBaked({5}));
}

TEST("a mesh that goes up in play has the entries of the fixed objects that draw it or were given it placed again, and no other's, and any other upload places none") {
    BakedWorld world(PLACES);
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshHandle level = world.resources.add(MeshAsset(sphere), "test:sphere:lod1");
    const MeshHandle other = world.resources.add(MeshAsset(sphere), "test:other");
    raise(world.mirror, world.resources);
    // Too far apart to be sent as one run.
    constexpr uint32_t DRAWS = 7;
    constexpr uint32_t GIVEN = DRAWS + 2 * GLObjectRuns::GAP;
    world.objects.draws[DRAWS].mesh = level;
    world.objects.bases[GIVEN]      = level;
    world.played();
    REQUIRE(world.placesAsBaked({}));
    const auto sentAfter = [&](const MeshHandle& mesh, const std::string& charts) {
        world.edit(mesh, [&](MeshAsset& edited) { edited.chartsOf = charts; });
        return world.played();
    };

    CHECK(sentAfter(other, "test:alone") == 0u);
    // Unwrapped on its own: the two read no place.
    CHECK(sentAfter(level, "test:alone") == 2 * GLLightmaps::ENTRY_BYTES);
    CHECK(world.placesAsBaked({DRAWS, GIVEN}));
    CHECK(sentAfter(level, sphere.chartsOf) == 2 * GLLightmaps::ENTRY_BYTES);
    CHECK(world.placesAsBaked({}));
    CHECK(world.played() == 0u);
}

TEST("a fixed object made movable reads no lightmap from that frame on, though it stands where it was baked") {
    BakedWorld world(8);
    world.played();
    world.objects.draws[3].fixed = false;
    world.change({3});
    world.played();
    CHECK(world.placesAsBaked({3}));
}

TEST("baked objects moved in one frame across a world have their entries sent up in a bounded number of copies, each as it now is") {
    BakedWorld world(PLACES);
    world.played();

    // More runs than a frame sends, each too far from the next to share one.
    std::vector<uint32_t> moved;
    for (uint32_t o = 1; o < PLACES; o += GLObjectRuns::GAP + 2) moved.push_back(o);
    REQUIRE(moved.size() > GLObjectRuns::MOST);
    for (const uint32_t o : moved) world.objects.models[o] = ELSEWHERE;
    world.change(moved);
    {
        const Copied copied(boundPlaces(world.maps));
        world.prepare();
        world.ring.endFrame();
        CHECK(copied.copies() > 0u);
        CHECK(copied.copies() <= GLObjectRuns::MOST);
    }
    CHECK(world.placesAsBaked(moved));
}

TEST("a bake of some lights' channels over the shown pages places no object of its own: shown, it is read where the last set was, its objects' places followed meanwhile") {
    BakedWorld world(PLACES);
    world.played();
    const GLuint places = boundPlaces(world.maps);
    const GLuint shown  = world.maps.shownPages().id();

    world.maps.beginPartialBake({});
    const GLuint baked = world.maps.bakingPages().id();
    CHECK(!world.maps.placing());
    CHECK(world.maps.bakePlacedCount() == 0u);
    // One moved from where it was baked as the bake runs.
    world.objects.models[5] = ELSEWHERE;
    world.change({5});
    world.played();
    world.maps.finishBake(world.ring, world.spent);

    REQUIRE(baked != shown);
    CHECK(world.maps.shownPages().id() == baked);
    CHECK(world.played() == 0u);
    CHECK(boundPlaces(world.maps) == places);
    CHECK(world.placesAsBaked({5}));
}

TEST("a frame drawn ends a baked world's places made a piece at a time: the rest are placed and sent up in it") {
    BakedWorld world(PLACES);
    world.covered();
    REQUIRE(!world.maps.written().isComplete());

    CHECK(world.played() == (PLACES - PIECE) * GLLightmaps::ENTRY_BYTES);
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({}));
}

TEST("a spawn or a removal in play in a baked world sends up the entries of the objects it changed alone, those sent kept as its buffer grows, each object reading its place as baked") {
    BakedWorld world(PLACES);
    world.played();
    REQUIRE(world.maps.written().isComplete());

    // A fixed object spawned whose key the bake never placed.
    world.spawn(PLACES + 1);
    world.change({PLACES});
    const uint32_t spawned = world.played();

    // The first object removed: the cull moves the spawned one into its gap.
    world.objects.draws[0]  = world.objects.draws[PLACES];
    world.objects.models[0] = world.objects.models[PLACES];
    world.objects.keys[0]   = world.objects.keys[PLACES];
    world.objects.bases[0]  = world.objects.bases[PLACES];
    world.resize(PLACES);
    world.change({0});
    const uint32_t removed = world.played();
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked({0}));

    // As many again spawned at once, past the buffer's room, their keys never placed.
    const GLuint before = boundPlaces(world.maps);
    std::vector<uint32_t> more;
    for (uint32_t o = PLACES; o < 2 * PLACES; ++o) {
        world.spawn(o + 2);
        more.push_back(o);
    }
    std::vector<uint32_t> none = more;
    none.push_back(0);
    world.change(std::move(more));
    const uint32_t grown = world.played();

    constexpr uint32_t ENTRY = GLLightmaps::ENTRY_BYTES;
    std::printf(
        "  sent up: %u bytes for a spawn, %u for a removal, %u for %u spawned at once, of %u whole\n",
        spawned,
        removed,
        grown,
        PLACES,
        PLACES * ENTRY
    );
    CHECK(spawned == ENTRY);
    CHECK(removed == ENTRY);
    CHECK(grown == PLACES * ENTRY);
    CHECK(boundPlaces(world.maps) != before);
    // Frames in flight still read the buffer it replaced.
    CHECK(glIsBuffer(before) == GL_TRUE);
    CHECK(world.maps.written().isComplete());
    CHECK(world.placesAsBaked(none));
}

TEST_WITH_INFO_LOG("a baked lamp moved in play has each layer of the pages and sky baked again cleared before the shown one is copied into it, as a layer a copy writes first leaves the driver to make it drawable at its next clear or level made") {
    Screen screen;
    Scene& scene    = screen.scene();
    const Room room = plainRoom(screen);
    Opened opened;
    constexpr int MOST = 1000;
    int before = -1;
    screen.play(MOST, [&](int frame) {
        if (frame == 1) {
            before = countInLog("Lightmaps baked again");
            opened.watch();
            scene.get<Transform>(room.lamp).position = {3.2f, 3.0f, -3.2f};
        }
        if (countInLog("Lightmaps baked again") > before) screen.finish();
    });
    std::printf("  %u layer(s) copied into, %u not cleared first\n", opened.copied(), opened.uncleared());
    REQUIRE(countInLog("Lightmaps baked again") > before);
    REQUIRE(opened.copied() > 0);
    CHECK(opened.uncleared() == 0);
}
