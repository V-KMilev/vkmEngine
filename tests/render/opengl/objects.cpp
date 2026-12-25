// Every object's transform on the GPU (GLObjectBuffer): written a piece at a time behind the loading screen, its columns grown ahead of need.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"

#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame/pose_buffer.h"
#include "core/frame/render_objects.h"
#include "core/frame_context.h"
#include "ecs/component/animation/animator.h"
#include "ecs/scene.h"
#include "frame/gl_object_buffer.h"
#include "gl_backend.h"
#include "storage/gl_held_objects.h"

#include "harness/check.h"
#include "harness/rig.h"
#include "harness/watch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t PIECE = GLHeldObjects::PIECE;

constexpr uint32_t REGION = 2 * PIECE * static_cast<uint32_t>(sizeof(glm::mat4));  ///< A frame's ring of two pieces' matrices: room for a piece of every column, and less than the objects below.

RenderObjects crowd(uint32_t count) {
    RenderObjects objects;
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec3 at(static_cast<float>(i), 0.0f, 0.0f);
        objects.draws.push_back(ObjectDraw{});
        objects.models.push_back(glm::translate(glm::mat4(1.0f), at));
        objects.skinFirst.push_back(i);
        objects.bounds.push_back(Math::AABB{at - glm::vec3(0.5f), at + glm::vec3(0.5f)});
    }
    objects.serial     = 1;
    objects.allChanged = true;
    return objects;
}

void next(RenderObjects& objects) {
    ++objects.serial;
    objects.allChanged = false;
    objects.changed.clear();
}

uint32_t covered(GLObjectBuffer& buffer, RenderObjects& objects, Vkm::OpenGL::StreamRing& ring) {
    buffer.upload(objects, true, ring, true);
    const uint32_t wrote = buffer.fill(objects, ring);
    ring.endFrame();
    next(objects);
    return wrote;
}

template <typename T>
std::vector<T> held(GLuint point, size_t count) {
    GLint buffer = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, point, &buffer);
    std::vector<T> read(count);
    glGetNamedBufferSubData(static_cast<GLuint>(buffer), 0, static_cast<GLsizeiptr>(count * sizeof(T)), read.data());
    return read;
}

bool holdsAll(const GLObjectBuffer& buffer, const RenderObjects& objects) {
    namespace SSBO = GLBindings::SSBOBindingPoints;
    buffer.bind();
    const std::vector<glm::mat4> models = held<glm::mat4>(SSBO::INSTANCE_MODELS, objects.models.size());
    const std::vector<uint32_t> bones   = held<uint32_t>(SSBO::INSTANCE_SKIN_BASE, objects.skinFirst.size());
    const std::vector<Math::AABB> boxes = held<Math::AABB>(SSBO::INSTANCE_BOXES, objects.bounds.size());
    for (uint32_t i = 0; i < models.size(); ++i) {
        if (models[i] != objects.models[i] || bones[i] != objects.skinFirst[i]) return false;
        if (boxes[i].min != objects.bounds[i].min || boxes[i].max != objects.bounds[i].max) return false;
    }
    return true;
}

} // namespace

TEST("a world's objects behind the loading screen go up a piece at a time, all of them through no more of the frame's ring than mostBytes() says, and are every one held once whole") {
    const Device device;
    RenderObjects objects = crowd(4 * PIECE + 7);
    constexpr uint32_t PIECES = 5;
    const auto most = static_cast<uint32_t>(GLObjectBuffer::mostBytes(objects.draws.size()));
    Vkm::OpenGL::StreamRing ring(most);
    GLObjectBuffer buffer;
    uint32_t pieces = 0;
    bool counted    = true;  // whether each fill wrote the piece written() said
    buffer.upload(objects, true, ring, true);
    while (!buffer.written().isComplete() && pieces < PIECES) {
        const uint32_t piece = buffer.written().piece();
        counted = counted && buffer.fill(objects, ring) == piece;
        ++pieces;
    }
    ring.endFrame();

    std::printf("  %zu objects up in %u pieces through a ring of %u bytes\n", objects.models.size(), pieces, most);
    REQUIRE(buffer.written().isComplete());
    CHECK(pieces == PIECES);
    CHECK(counted);
    // The ring never grew.
    CHECK(!ring.fits(most + 1));
    CHECK(holdsAll(buffer, objects));
}

TEST("an object buffer's column holding more than FILL_MARK of the room made for it is grown ahead, a column a piece, what it holds kept, and not again until its objects pass the mark of the new room") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects objects = crowd(PIECE);
    GLObjectBuffer buffer;
    buffer.upload(objects, true, ring);
    // Each column of the boxed copies, matrices, flags, first bones and boxes, outgrows its empty start.
    constexpr uint32_t CARRIED = 4;
    uint32_t grown = 0;
    while (buffer.outgrowing() && grown <= CARRIED) {
        buffer.grow(ring);
        ++grown;
    }
    ring.endFrame();
    CHECK(grown == CARRIED);
    CHECK(holdsAll(buffer, objects));

    // The room grown for these objects keeps them under FILL_MARK and one more passes it, as it is rounded up by less than a byte.
    buffer.upload(objects, true, ring);
    ring.endFrame();
    CHECK(!buffer.outgrowing());
    RenderObjects more = crowd(PIECE + 1);
    more.serial = objects.serial + 1;
    buffer.upload(more, true, ring);
    ring.endFrame();
    CHECK(buffer.outgrowing());
}

TEST("an object changed while its world goes up behind the loading screen is held as it now is, whether the copy had it yet or not") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects objects = crowd(4 * PIECE + 7);
    GLObjectBuffer buffer;
    covered(buffer, objects, ring);

    // One the first frame wrote and one past it moved.
    for (const uint32_t moved : {5u, 4 * PIECE + 3}) {
        objects.models[moved] = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 9.0f, 0.0f));
        objects.changed.push_back(moved);
    }
    while (covered(buffer, objects, ring) > 0) {}
    REQUIRE(buffer.written().isComplete());
    CHECK(holdsAll(buffer, objects));
}

TEST("a world that replaces one whose objects are going up has its own go up a piece at a time too, and is held once every one is up") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects first = crowd(4 * PIECE + 7);
    GLObjectBuffer buffer;
    covered(buffer, first, ring);
    REQUIRE(!buffer.written().isComplete());

    // Another world, fewer of its objects, each elsewhere.
    buffer.arrive();
    RenderObjects other = crowd(3 * PIECE + 5);
    for (uint32_t i = 0; i < other.models.size(); ++i) other.models[i][3].y = 7.0f;
    other.serial = first.serial;
    CHECK(buffer.written().total() == 0u);
    CHECK(buffer.written().done() == 0u);
    CHECK(covered(buffer, other, ring) == PIECE);
    CHECK(buffer.written().isFirstFill());
    CHECK(buffer.written().done() == PIECE);
    while (covered(buffer, other, ring) > 0) {}
    REQUIRE(buffer.written().isComplete());
    CHECK(holdsAll(buffer, other));
}

TEST("a frame drawn ends a paced copy of a world's objects: it holds every one") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects objects = crowd(4 * PIECE + 7);
    GLObjectBuffer buffer;
    covered(buffer, objects, ring);
    REQUIRE(!buffer.written().isComplete());

    buffer.upload(objects, true, ring);
    ring.endFrame();
    CHECK(buffer.written().isCompleteFor(objects));
    CHECK(holdsAll(buffer, objects));
}

TEST("an object buffer that carries another column than the frame before writes every object of it") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects objects = crowd(PIECE + 7);
    GLObjectBuffer buffer;
    buffer.upload(objects, false, ring);
    ring.endFrame();
    next(objects);

    buffer.upload(objects, true, ring);
    ring.endFrame();
    CHECK(buffer.written().isCompleteFor(objects));
    CHECK(holdsAll(buffer, objects));
}

TEST("the first animated figure to come into a world has no other object sent up again, and the last to go has none either") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId red = yard(scene, screen.resources()).red;
    Animator animator;
    animator.skeleton = addRig(screen.resources());
    const Watch& seen = watch(screen.game());
    const GLHeldObjects& written = screen.gl().objects().written();

    std::array<bool, 3> posed{};
    std::array<bool, 3> kept{};  // whether the copies were never begun again
    screen.play(3, [&](int frame) {
        const auto at = static_cast<size_t>(frame - 1);
        const PoseBuffer* poses = seen.frame().poses;
        posed[at] = poses && !poses->slices().empty();
        kept[at]  = written.isFirstFill();
        if (frame == 1) scene.add(red, animator);
        if (frame == 2) scene.remove<Animator>(red);
    });

    REQUIRE((posed == std::array<bool, 3>{false, true, false}));
    REQUIRE(kept[0]);
    CHECK(kept[1]);
    CHECK(kept[2]);
}

TEST("a world whose every frame has its objects begun again, as one that moves something fixed in each does, is up whole in every frame behind the loading screen") {
    const Device device;
    Vkm::OpenGL::StreamRing ring(REGION);
    RenderObjects objects = crowd(4 * PIECE + 7);
    GLObjectBuffer buffer;
    covered(buffer, objects, ring);
    REQUIRE(!buffer.written().isComplete());

    bool whole = true;
    for (uint32_t frame = 0; frame < 3; ++frame) {
        for (uint32_t i = 0; i < objects.models.size(); ++i) objects.models[i][3].y += 1.0f;
        objects.allChanged = true;
        buffer.upload(objects, true, ring, true);
        ring.endFrame();
        whole = whole && buffer.written().isCompleteFor(objects) && holdsAll(buffer, objects);
        next(objects);
    }
    CHECK(whole);
}
