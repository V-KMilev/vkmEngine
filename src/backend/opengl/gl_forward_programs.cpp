#include "gl_forward_programs.h"

#include "vkm_log/assert.h"

#include "asset/gl_material.h"

namespace Vkm::Engine {

GLForwardPrograms::Programs::Programs()
    : pbr("scene/forward/pbr")
    , plain("scene/forward/pbr", {"PLAIN", "DEEP_SNOW"})
    , skinned("scene/forward/pbr", {"SKINNED"})
    , plainSkinned("scene/forward/pbr", {"SKINNED", "PLAIN"})
    , baked("scene/forward/pbr", {"BAKED"})
    , bakedPlain("scene/forward/pbr", {"PLAIN", "BAKED"})
    , layered("scene/forward/pbr", {"PLAIN", "LAYERED", "BAKED"})
    , pbrCells("scene/forward/pbr", {"DECAL_CELLS"})
    , plainCells("scene/forward/pbr", {"PLAIN", "DECAL_CELLS"})
    , skinnedCells("scene/forward/pbr", {"SKINNED", "DECAL_CELLS"})
    , plainSkinnedCells("scene/forward/pbr", {"SKINNED", "PLAIN", "DECAL_CELLS"})
    , water("scene/forward/water")
{
    // drawLit keeps a slot for each program.
    static_assert(sizeof(Programs) == COUNT * sizeof(Vkm::OpenGL::Shader), "COUNT is every program");
}

GLForwardPrograms::GLForwardPrograms() = default;

GLForwardPrograms::~GLForwardPrograms() = default;

GLForwardPrograms::Kind GLForwardPrograms::kindOf(const GLMaterial* material, bool skinned) {
    if (!material) return Kind::Whole;
    // A layered material's layers are a static surface's.
    if (material->layered() && !skinned) return Kind::Layered;
    return material->plain() ? Kind::Plain : Kind::Whole;
}

Vkm::OpenGL::Shader& GLForwardPrograms::programFor(const GLMaterial* material, bool skinned, bool baked, bool cells) {
    VKM_ASSERT(!(baked && cells), "the baked programs draw the opaque bucket, which takes its decals from the box draw");
    Programs& p = m_programs;
    switch (kindOf(material, skinned)) {
        case Kind::Plain:
            if (cells) return skinned ? p.plainSkinnedCells : p.plainCells;
            return skinned ? p.plainSkinned : baked ? p.bakedPlain : p.plain;
        case Kind::Whole:
            if (cells) return skinned ? p.skinnedCells : p.pbrCells;
            return skinned ? p.skinned : baked ? p.baked : p.pbr;
        case Kind::Layered:
            VKM_ASSERT(!cells, "a layered material is opaque, and takes its decals from the box draw");
            return p.layered;
    }
    return p.pbr;
}

Vkm::OpenGL::Shader& GLForwardPrograms::water() {
    return m_programs.water;
}

Vkm::OpenGL::Shader& GLForwardPrograms::snow() {
    return m_programs.plain;
}

} // namespace Vkm::Engine
