#include "gl_forward_programs.h"

#include "asset/gl_material.h"

namespace Vkm::Engine {

GLForwardPrograms::Programs::Programs()
    : pbr("scene/forward/pbr")
    , plain("scene/forward/pbr", {"PLAIN"})
    , layered("scene/forward/pbr", {"PLAIN", "LAYERED"})
    , skinned("scene/forward/pbr", {"SKINNED"})
    , plainSkinned("scene/forward/pbr", {"SKINNED", "PLAIN"})
    , baked("scene/forward/pbr", {"BAKED"})
    , bakedPlain("scene/forward/pbr", {"PLAIN", "BAKED"})
    , bakedLayered("scene/forward/pbr", {"PLAIN", "LAYERED", "BAKED"})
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

Vkm::OpenGL::Shader& GLForwardPrograms::programFor(const GLMaterial* material, bool skinned, bool baked) {
    Programs& p = m_programs;
    switch (kindOf(material, skinned)) {
        case Kind::Plain:   return skinned ? p.plainSkinned : baked ? p.bakedPlain : p.plain;
        case Kind::Whole:   return skinned ? p.skinned : baked ? p.baked : p.pbr;
        case Kind::Layered: return baked ? p.bakedLayered : p.layered;
    }
    return p.pbr;
}

Vkm::OpenGL::Shader& GLForwardPrograms::water() {
    return m_programs.water;
}

} // namespace Vkm::Engine
