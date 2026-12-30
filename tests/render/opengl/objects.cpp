// Every object's transform on the GPU (GLObjectBuffer): each frame it is drawn from holds every object.

#include <algorithm>
#include <cstdint>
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
#include "ecs/scene.h"
#include "frame/gl_object_buffer.h"
#include "gl_backend.h"
#include "storage/gl_held_objects.h"

#include "harness/check.h"
#include "harness/rig.h"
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
