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
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "gl_shader_constants.h"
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

void spawn(RenderObjects& objects, MeshHandle given, uint64_t key) {
    ObjectDraw draw;
    draw.mesh  = given;
    draw.fixed = true;
    objects.draws.push_back(draw);
    objects.models.push_back(glm::mat4(1.0f));
    objects.keys.push_back(key);
    objects.bases.push_back(given);
}

// They are fixed, so RenderObjects::remade lists them too.
void change(RenderObjects& objects, std::vector<uint32_t> which) {
    objects.changed = which;
    objects.remade  = std::move(which);
}

void next(RenderObjects& objects) {
    ++objects.serial;
    objects.allChanged = false;
    change(objects, {});
}

void resize(RenderObjects& objects, uint32_t count) {
    objects.draws.resize(count);
    objects.models.resize(count);
    objects.keys.resize(count);
    objects.bases.resize(count);
}

// The frame before stood them elsewhere, so only an entry sent since holds an object's place.
RenderObjects bakedWorld(
    GLLightmaps& maps,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing& ring,
    GLSpentTextures& spent,
    MeshHandle given,
    uint32_t count
) {
    RenderObjects objects;
    GLLightmaps::Places places;
    for (uint32_t o = 0; o < count; ++o) {
        spawn(objects, given, o + 1);
        GLLightmaps::ObjectLightmap& place = places[o + 1].lightmap;
        place.page.x        = 0;
        place.scaleOffset.z = static_cast<float>(o);
    }
    objects.serial = 1;
    maps.beginBake(objects, mirror, std::move(places), 1, {});
    maps.finishBake(ring, spent);
    for (uint32_t o = 0; o < count; ++o) objects.models[o] = ELSEWHERE;
    ++objects.serial;
    objects.allChanged = true;
    maps.prepare(objects, mirror, ring);
    ring.endFrame();
    for (uint32_t o = 0; o < count; ++o) objects.models[o] = glm::mat4(1.0f);
    ++objects.serial;
    objects.allChanged = true;
    maps.arrive();
    return objects;
}

uint32_t covered(
    GLLightmaps& maps,
    RenderObjects& objects,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing& ring
) {
    maps.prepare(objects, mirror, ring, true);
    const uint32_t placed = maps.placeShown(objects, mirror, ring);
    ring.endFrame();
    next(objects);
    return placed;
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

uint32_t played(
    GLLightmaps& maps,
    RenderObjects& objects,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing& ring
) {
    const Copied copied(boundPlaces(maps));
    maps.prepare(objects, mirror, ring);
    ring.endFrame();
    next(objects);
    return copied.bytes();
}

bool placesAsBaked(const GLLightmaps& maps, const RenderObjects& objects, const std::vector<uint32_t>& moved) {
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
    const Device device;
    // GLAssetPrograms builds its programs when it is made, and they need the prelude.
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLLightmaps maps;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    const GLAssetMirror mirror(uploads, spent);
    Vkm::OpenGL::StreamRing ring;
    const RenderObjects objects;

    // A bake shown lets go of the set of no page, and a second one of the first.
    maps.beginBake(objects, mirror, {}, 1, {});
    const GLuint first = maps.bakingPages().id();
    maps.finishBake(ring, spent);
    maps.beginBake(objects, mirror, {}, 1, {});
    maps.finishBake(ring, spent);

    // A third dropped a frame later: the first still has its frames to run.
    frame(maps, ring, spent);
    maps.beginBake(objects, mirror, {}, 1, {});
    const GLuint dropped = maps.bakingPages().id();
    maps.dropBake(ring, spent);
    CHECK(spent.count() == 6u);
    for (uint32_t frames = 1; frames < RETIRE_FRAMES; ++frames) frame(maps, ring, spent);
    CHECK(glIsTexture(first) == GL_TRUE);
    // A texture a frame: the set of no page's two, then the first's pages.
    for (int freed = 0; freed < 3; ++freed) frame(maps, ring, spent);
    CHECK(glIsTexture(first) == GL_FALSE);
    CHECK(glIsTexture(dropped) == GL_TRUE);
    for (int freed = 0; freed < 3; ++freed) frame(maps, ring, spent);
    CHECK(glIsTexture(dropped) == GL_FALSE);
    CHECK(spent.count() == 0u);
    CHECK(glIsTexture(maps.shownPages().id()) == GL_TRUE);
}

TEST("a replaced world's lightmaps are let go of, and kept while the world loads and while frames in flight draw with them") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLLightmaps maps;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    const GLAssetMirror mirror(uploads, spent);
    Vkm::OpenGL::StreamRing ring;
    const RenderObjects objects;

    maps.beginBake(objects, mirror, {}, 1, {});
    const GLuint shown = maps.bakingPages().id();
    maps.finishBake(ring, spent);
    maps.beginBake(objects, mirror, {}, 1, {});
    const GLuint baking = maps.bakingPages().id();

    maps.clear();
    CHECK(!maps.baking());
    CHECK(!maps.any());

    // The new world loading: only the set of no page, let go of before, is freed.
    for (uint32_t frames = 0; frames < 4 * RETIRE_FRAMES; ++frames) frame(maps, ring, spent, true);
    CHECK(spent.count() == 0u);
    CHECK(glIsTexture(shown) == GL_TRUE);
    CHECK(glIsTexture(baking) == GL_TRUE);

    // In play they go a texture a frame, once no frame in flight reads them.
    for (uint32_t frames = 0; frames < RETIRE_FRAMES; ++frames) frame(maps, ring, spent);
    CHECK(spent.count() == 4u);
    CHECK(glIsTexture(shown) == GL_TRUE);
    for (int freed = 0; freed < 4; ++freed) frame(maps, ring, spent);
    CHECK(spent.count() == 0u);
    CHECK(glIsTexture(shown) == GL_FALSE);
    CHECK(glIsTexture(baking) == GL_FALSE);
}

TEST("a fixed object drawing a level reads the lightmap of the mesh it was given, and one drawing a mesh unwrapped on its own does not") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;

    // The cooked sphere, a level of it sharing its charts, and a copy with charts of its own.
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    REQUIRE(!sphere.chartsOf.empty());
    MeshAsset alone = sphere;
    alone.chartsOf = "test:alone";
    const MeshHandle given = resources.add(MeshAsset(sphere), "test:rock");
    const std::array<MeshHandle, 3> drawn = {
        given,
        resources.add(MeshAsset(sphere), "test:rock:lod1"),
        resources.add(std::move(alone), "test:alone")
    };
    for (const MeshHandle& mesh : drawn) mirror.ensureDrawn(mesh, {}, resources);

    // Three fixed objects given the sphere, baked on the first page.
    RenderObjects objects;
    GLLightmaps::Places places;
    for (uint32_t o = 0; o < drawn.size(); ++o) {
        ObjectDraw draw;
        draw.mesh  = drawn[o];
        draw.fixed = true;
        objects.draws.push_back(draw);
        objects.models.push_back(glm::mat4(1.0f));
        objects.keys.push_back(o + 1);
        objects.bases.push_back(given);
        places[o + 1].lightmap.page.x = 0;
    }
    maps.beginBake(objects, mirror, places, 1, {});
    Vkm::OpenGL::StreamRing ring;
    maps.finishBake(ring, spent);
    maps.prepare(objects, mirror, ring);
    maps.bindObjects();

    // Each object's place as the forward shader reads it.
    GLint buffer = 0;
    glGetIntegeri_v(
        GL_SHADER_STORAGE_BUFFER_BINDING,
        GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP,
        &buffer
    );
    std::array<GLLightmaps::ObjectLightmap, 3> placed{};
    glGetNamedBufferSubData(static_cast<GLuint>(buffer), 0, sizeof(placed), placed.data());
    CHECK(placed[0].page.x == 0);
    CHECK(placed[1].page.x == 0);
    CHECK(placed[2].page.x == -1);
}

TEST("a lightmap set of no page places no object, as no draw reads one: what it binds is its one entry of none") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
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
    maps.prepare(objects, mirror, ring);
    maps.bindObjects();

    GLint64 bytes = 0;
    glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_SIZE, GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP, &bytes);
    REQUIRE(!maps.any());
    CHECK(bytes == static_cast<GLint64>(sizeof(GLLightmaps::ObjectLightmap)));
}

TEST("a baked world started over behind the loading screen has its objects placed in its lightmaps and their entries sent up a piece at a time, each a unit done of those the set needs, and is placed once every one is") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);

    bool counted = true;  // Each piece named, then counted done, and only its entries sent up.
    for (uint32_t piece = 0; piece < PIECES; ++piece) {
        maps.prepare(objects, mirror, ring, true);
        const uint32_t placed  = piece * PIECE;
        const uint32_t lacking = std::min(PLACES - placed, PIECE);
        counted = counted && maps.written().done() == placed && maps.written().piece() == lacking;
        const Copied copied(boundPlaces(maps));
        counted = counted && covered(maps, objects, mirror, ring) == lacking;
        counted = counted && copied.bytes() == lacking * GLLightmaps::ENTRY_BYTES;
    }
    CHECK(counted);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {}));
}

TEST("a baked world's places made a piece at a time are its objects' as they are in the end, though some placed and some not yet are moved, removed, spawned or put in a gap meanwhile") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    constexpr uint32_t WORLD = 5 * PIECE - 5;
    // One placed by the first piece, and one by the last.
    constexpr uint32_t EARLY = 5;
    constexpr uint32_t LATE  = 4 * PIECE + 5;
    RenderObjects objects    = bakedWorld(maps, mirror, ring, spent, given, WORLD);
    covered(maps, objects, mirror, ring);

    objects.models[EARLY] = ELSEWHERE;
    objects.models[LATE]  = ELSEWHERE;
    change(objects, {EARLY, LATE});
    covered(maps, objects, mirror, ring);

    // Two the bake never placed spawned, then the one after each removed: the cull moves the spawned ones into the gaps.
    spawn(objects, given, WORLD + 1);
    spawn(objects, given, WORLD + 2);
    change(objects, {WORLD, WORLD + 1});
    covered(maps, objects, mirror, ring);
    objects.keys[EARLY + 1] = WORLD + 2;
    objects.keys[LATE + 1]  = WORLD + 1;
    resize(objects, WORLD);
    change(objects, {EARLY + 1, LATE + 1});
    covered(maps, objects, mirror, ring);
    REQUIRE(maps.written().done() == 4 * PIECE);

    // The last removed, which no change names, then spawned again.
    resize(objects, WORLD - 1);
    covered(maps, objects, mirror, ring);
    CHECK(maps.written().isComplete());
    spawn(objects, given, WORLD);
    change(objects, {WORLD - 1});
    CHECK(covered(maps, objects, mirror, ring) == 1u);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {EARLY, LATE, EARLY + 1, LATE + 1}));

    // All but the first few removed, then a crowd spawned: placed a piece at a time, and complete once the unplaced are removed.
    resize(objects, EARLY);
    covered(maps, objects, mirror, ring);
    CHECK(maps.written().isComplete());
    std::vector<uint32_t> crowd;
    for (uint32_t o = EARLY; o < WORLD; ++o) {
        spawn(objects, given, o + 1);
        crowd.push_back(o);
    }
    change(objects, std::move(crowd));
    CHECK(covered(maps, objects, mirror, ring) == PIECE);
    CHECK(!maps.written().isComplete());
    resize(objects, PIECE);
    covered(maps, objects, mirror, ring);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {}));
}

TEST("a baked world started over again while its places are made a piece at a time has them made so anew, none at once") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    covered(maps, objects, mirror, ring);
    REQUIRE(maps.written().done() == PIECE);

    // The same world again, its lightmaps kept.
    maps.arrive();
    CHECK(!maps.written().isComplete());
    CHECK(maps.written().piece() == 0u);
    objects.allChanged = true;
    CHECK(covered(maps, objects, mirror, ring) == PIECE);
    CHECK(maps.written().done() == PIECE);
    CHECK(maps.written().isFirstFill());
    while (covered(maps, objects, mirror, ring) > 0) {}
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {}));
}

TEST("a bake's set under way as its world starts over has its objects placed anew a piece at a time, none at once") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    // Some of its objects placed as the world starts over, then every one.
    for (const uint32_t placed : {PIECE, PLACES}) {
        maps.beginBake(objects, mirror, {}, 1, {});
        maps.placeBaking(objects, mirror, placed);
        REQUIRE(maps.bakePlacedCount() == placed);
        maps.arrive();
        ++objects.serial;
        objects.allChanged = true;
        // The frame that prepares the shown set leaves the bake to place its objects anew.
        maps.prepare(objects, mirror, ring, true);
        CHECK(maps.placing());
        CHECK(maps.bakePlacedCount() == 0u);
        maps.placeBaking(objects, mirror, PIECE);
        CHECK(maps.bakePlacedCount() == PIECE);
        while (maps.placeBaking(objects, mirror, PIECE) > 0) {}
        CHECK(maps.bakePlacedCount() == PLACES);
        maps.dropBake(ring, spent);
    }
}

TEST("a bake's set whose objects are all placed follows the frames until it is shown, and lacks none then") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, 8);
    maps.beginBake(objects, mirror, {}, 1, {});
    REQUIRE(maps.placeBaking(objects, mirror, PIECE) == 8u);
    for (int frame = 0; frame < 2; ++frame) played(maps, objects, mirror, ring);
    maps.prepare(objects, mirror, ring);
    maps.finishBake(ring, spent);
    CHECK(maps.written().isCompleteFor(objects));
}

TEST("a bake's set half placed goes on from where it was, a piece at a time, after frames whose bakes wait, as for an asset to go up") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    played(maps, objects, mirror, ring);
    GLLightmaps::Places places;
    for (uint32_t o = 0; o < PLACES; ++o) {
        GLLightmaps::ObjectLightmap& place = places[o + 1].lightmap;
        place.page.x        = 0;
        place.scaleOffset.z = static_cast<float>(o);
    }
    maps.prepare(objects, mirror, ring);
    maps.beginBake(objects, mirror, std::move(places), 1, {});
    REQUIRE(maps.placeBaking(objects, mirror, PIECE) == PIECE);
    next(objects);

    // One already placed moved, in frames that place no more.
    objects.models[5] = ELSEWHERE;
    change(objects, {5});
    for (int frame = 0; frame < 3; ++frame) {
        played(maps, objects, mirror, ring);
        CHECK(maps.bakePlacedCount() == PIECE);
    }
    maps.prepare(objects, mirror, ring);
    CHECK(maps.placeBaking(objects, mirror, PIECE) == PIECE);
    while (maps.placeBaking(objects, mirror, PIECE) > 0) {}
    maps.finishBake(ring, spent);
    CHECK(maps.written().isCompleteFor(objects));
    CHECK(placesAsBaked(maps, objects, {5}));
}

TEST("a mesh that goes up in play has the entries of the fixed objects that draw it or were given it placed again, and no other's, and any other upload places none") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshHandle given = resources.add(MeshAsset(sphere), "test:rock");
    const MeshHandle level = resources.add(MeshAsset(sphere), "test:rock:lod1");
    const MeshHandle other = resources.add(MeshAsset(sphere), "test:other");
    raise(mirror, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    // Too far apart to be sent as one run.
    constexpr uint32_t DRAWS = 7;
    constexpr uint32_t GIVEN = DRAWS + 2 * GLObjectRuns::GAP;
    objects.draws[DRAWS].mesh = level;
    objects.bases[GIVEN]      = level;
    played(maps, objects, mirror, ring);
    REQUIRE(placesAsBaked(maps, objects, {}));
    const auto sentAfter = [&](const MeshHandle& mesh, const std::string& charts) {
        resources.edit(mesh).chartsOf = charts;
        resources.commit(mesh);
        raise(mirror, resources);
        return played(maps, objects, mirror, ring);
    };

    CHECK(sentAfter(other, "test:alone") == 0u);
    // Unwrapped on its own: the two read no place.
    CHECK(sentAfter(level, "test:alone") == 2 * GLLightmaps::ENTRY_BYTES);
    CHECK(placesAsBaked(maps, objects, {DRAWS, GIVEN}));
    CHECK(sentAfter(level, sphere.chartsOf) == 2 * GLLightmaps::ENTRY_BYTES);
    CHECK(placesAsBaked(maps, objects, {}));
    CHECK(played(maps, objects, mirror, ring) == 0u);
}

TEST("a fixed object made movable reads no lightmap from that frame on, though it stands where it was baked") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, 8);
    played(maps, objects, mirror, ring);
    objects.draws[3].fixed = false;
    change(objects, {3});
    played(maps, objects, mirror, ring);
    CHECK(placesAsBaked(maps, objects, {3}));
}

TEST("baked objects moved in one frame across a world have their entries sent up in a bounded number of copies, each as it now is") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    played(maps, objects, mirror, ring);

    // More runs than a frame sends, each too far from the next to share one.
    std::vector<uint32_t> moved;
    for (uint32_t o = 1; o < PLACES; o += GLObjectRuns::GAP + 2) moved.push_back(o);
    REQUIRE(moved.size() > GLObjectRuns::MOST);
    for (const uint32_t o : moved) objects.models[o] = ELSEWHERE;
    change(objects, moved);
    {
        const Copied copied(boundPlaces(maps));
        maps.prepare(objects, mirror, ring);
        ring.endFrame();
        CHECK(copied.copies() > 0u);
        CHECK(copied.copies() <= GLObjectRuns::MOST);
    }
    CHECK(placesAsBaked(maps, objects, moved));
}

TEST("a bake of some lights' channels over the shown pages places no object of its own: shown, it is read where the last set was, its objects' places followed meanwhile") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    played(maps, objects, mirror, ring);
    const GLuint places = boundPlaces(maps);
    const GLuint shown  = maps.shownPages().id();

    maps.beginPartialBake({});
    const GLuint baked = maps.bakingPages().id();
    CHECK(!maps.placing());
    CHECK(maps.bakePlacedCount() == 0u);
    // One moved from where it was baked as the bake runs.
    objects.models[5] = ELSEWHERE;
    change(objects, {5});
    played(maps, objects, mirror, ring);
    maps.finishBake(ring, spent);

    REQUIRE(baked != shown);
    CHECK(maps.shownPages().id() == baked);
    CHECK(played(maps, objects, mirror, ring) == 0u);
    CHECK(boundPlaces(maps) == places);
    CHECK(placesAsBaked(maps, objects, {5}));
}

TEST("a frame drawn ends a baked world's places made a piece at a time: the rest are placed and sent up in it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    covered(maps, objects, mirror, ring);
    REQUIRE(!maps.written().isComplete());

    CHECK(played(maps, objects, mirror, ring) == (PLACES - PIECE) * GLLightmaps::ENTRY_BYTES);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {}));
}

TEST("a spawn or a removal in play in a baked world sends up the entries of the objects it changed alone, those sent kept as its buffer grows, each object reading its place as baked") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    ResourceManager resources;
    GLAssetPrograms uploads;
    GLSpentTextures spent;
    GLAssetMirror mirror(uploads, spent);
    GLLightmaps maps;
    Vkm::OpenGL::StreamRing ring;
    const MeshHandle given = resources.add(engineShape(EngineShapes::SPHERE), "test:rock");
    mirror.ensureDrawn(given, {}, resources);
    RenderObjects objects = bakedWorld(maps, mirror, ring, spent, given, PLACES);
    played(maps, objects, mirror, ring);
    REQUIRE(maps.written().isComplete());

    // A fixed object spawned whose key the bake never placed.
    spawn(objects, given, PLACES + 1);
    change(objects, {PLACES});
    const uint32_t spawned = played(maps, objects, mirror, ring);

    // The first object removed: the cull moves the spawned one into its gap.
    objects.draws[0]  = objects.draws[PLACES];
    objects.models[0] = objects.models[PLACES];
    objects.keys[0]   = objects.keys[PLACES];
    objects.bases[0]  = objects.bases[PLACES];
    resize(objects, PLACES);
    change(objects, {0});
    const uint32_t removed = played(maps, objects, mirror, ring);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, {0}));

    // As many again spawned at once, past the buffer's room, their keys never placed.
    const GLuint before = boundPlaces(maps);
    std::vector<uint32_t> more;
    for (uint32_t o = PLACES; o < 2 * PLACES; ++o) {
        spawn(objects, given, o + 2);
        more.push_back(o);
    }
    std::vector<uint32_t> none = more;
    none.push_back(0);
    change(objects, std::move(more));
    const uint32_t grown = played(maps, objects, mirror, ring);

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
    CHECK(boundPlaces(maps) != before);
    // Frames in flight still read the buffer it replaced.
    CHECK(glIsBuffer(before) == GL_TRUE);
    CHECK(maps.written().isComplete());
    CHECK(placesAsBaked(maps, objects, none));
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
