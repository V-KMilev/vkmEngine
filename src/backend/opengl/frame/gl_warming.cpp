#include "frame/gl_warming.h"

#include <algorithm>

#include "core/frame/render_objects.h"

namespace Vkm::Engine {

namespace {

bool contains(const std::vector<bool>& ids, uint32_t id) { return id < ids.size() && ids[id]; }

void add(std::vector<bool>& ids, uint32_t id) {
    if (id >= ids.size()) ids.resize(id + 1, false);
    ids[id] = true;
}

bool remove(std::vector<bool>& ids, uint32_t id) {
    if (!contains(ids, id)) return false;
    ids[id] = false;
    return true;
}

// The scene's list leaves out what only the eye sees, such as a player's arms.
template<typename Visit>
void forEachDrawn(const RenderObjects& objects, const Visit& visit) {
    for (const uint32_t object : objects.scene)   visit(object);
    for (const uint32_t object : objects.visible) visit(object);
}

} // namespace

void GLWarming::begin(const RenderObjects& objects) {
    m_count = objects.draws.size();
    forEachDrawn(objects, [&](uint32_t object) {
        const uint32_t material = objects.draws[object].material.id();
        const uint32_t mesh     = objects.draws[object].mesh.id();
        if (!contains(m_drawn.materials, material)) add(m_owed.materials, material);
        if (!contains(m_drawn.meshes, mesh)) add(m_owed.meshes, mesh);
    });
    m_serial = objects.serial;
    list(objects);
}

void GLWarming::follow(const RenderObjects& objects) {
    // Objects that only moved show what they did. One gone from the end is in neither list.
    const bool kept  = objects.followsOn(m_serial) && objects.remade.empty() && objects.draws.size() >= m_count;
    const bool alike = objects.serial == m_serial || kept;
    m_serial = objects.serial;
    m_count  = objects.draws.size();
    if (!alike) list(objects);
}

void GLWarming::list(const RenderObjects& objects) {
    m_listed.clear();
    m_next = 0;
    m_rest = m_owed;
    forEachDrawn(objects, [&](uint32_t object) {
        const ObjectDraw& draw = objects.draws[object];
        const bool newLook     = remove(m_rest.materials, draw.material.id());
        const bool newMesh     = remove(m_rest.meshes, draw.mesh.id());
        if (newLook || newMesh) m_listed.push_back(object);
    });
}

const std::vector<uint32_t>& GLWarming::slice(const RenderObjects& objects, size_t count) {
    m_slice.clear();
    const size_t end = m_next + std::min(count, m_listed.size() - m_next);
    for (; m_next < end; ++m_next) {
        const uint32_t object   = m_listed[m_next];
        const uint32_t material = objects.draws[object].material.id();
        const uint32_t mesh     = objects.draws[object].mesh.id();
        remove(m_owed.materials, material);
        remove(m_owed.meshes, mesh);
        add(m_drawn.materials, material);
        add(m_drawn.meshes, mesh);
        m_slice.push_back(object);
    }
    m_done += static_cast<uint32_t>(m_slice.size());
    return m_slice;
}

void GLWarming::forget() {
    for (Ids* ids : {&m_drawn, &m_owed}) {
        ids->materials.clear();
        ids->meshes.clear();
    }
    m_listed.clear();
    m_next = 0;
    m_done = 0;
}

} // namespace Vkm::Engine
