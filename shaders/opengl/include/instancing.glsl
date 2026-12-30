/** Per-instance transforms, through an object index into b_models. The instance attribute holds the object's index and, above INSTANCE_OBJECT_BITS, how the eye's draw fades it (fade.glsl). With INSTANCE_RIMS it names an outline's rim instead, whose object the including stage's rimObject() gives. The including stage declares aPos first. */
layout(location = ATTR_INSTANCE) in uint aInstance;

#ifdef INSTANCE_RIMS
uint rimObject(uint rim);

uint instanceObject() { return rimObject(aInstance); }
#else
uint instanceObject() { return aInstance & INSTANCE_OBJECT_MASK; }
#endif

/// For fade.glsl's fadeCover; zero draws the instance whole.
uint instanceFade() { return aInstance & ~INSTANCE_OBJECT_MASK; }

#include "objects.glsl"
#include "wind.glsl"
#ifdef SKINNED
// Linear-blend skinning from a second vertex buffer (GLMesh, docs/animation/inside.md, "The GPU path"). The weights sum to exactly 1, so nothing renormalizes them.
layout(location = ATTR_BONES) in uvec4 aBones;    ///< Into this rig's slice of the palette.
layout(location = ATTR_WEIGHTS) in vec4  aWeights;  ///< Sum to exactly 1.

layout(std430, binding = SSBO_SKIN_PALETTE) readonly buffer SkinPalette { mat4 b_skin[]; };

mat4 skinMatrix(uint base) {
    return aWeights.x * b_skin[base + aBones.x]
        + aWeights.y * b_skin[base + aBones.y]
        + aWeights.z * b_skin[base + aBones.z]
        + aWeights.w * b_skin[base + aBones.w];
}

/// @p model places the rig in the world: skinned vertices are in rig-root space.
vec4 skinnedWorldPosition(mat4 model, uint base) {
    return model * (skinMatrix(base) * vec4(aPos, 1.0));
}

/// Each object's first bone in the frame's palette, by object index.
layout(std430, binding = SSBO_INSTANCE_SKIN_BASE) readonly buffer InstanceSkinBase { uint b_skinBase[]; };

uint instanceSkinBase() { return b_skinBase[instanceObject()]; }
#endif

mat4 instanceModel() { return b_models[instanceObject()]; }

/// The vertex's world position, as the wind bends it: one expression, so that the prepass and the forward pass agree to the bit (GLDepth::EYE_TEST_EQUAL).
vec4 instanceWorldPosition() {
#ifdef SKINNED
    return skinnedWorldPosition(instanceModel(), instanceSkinBase());
#else
    const mat4 model = instanceModel();
    const vec3 still = (model * vec4(aPos, 1.0)).xyz;
    return vec4(windBends(still, model[3].xyz, objectSway(instanceObject())), 1.0);
#endif
}

/// The cofactor of @p model's upper 3x3: transpose(inverse()) times the determinant, so normalize what it gives. The determinant's sign is put back, so that a mirrored instance's normals face out.
mat3 normalMatrix(mat4 model) {
    const vec3 m0 = model[0].xyz;
    const vec3 m1 = model[1].xyz;
    const vec3 m2 = model[2].xyz;
    const vec3 c0 = cross(m1, m2);
    return mat3(c0, cross(m2, m0), cross(m0, m1)) * (dot(m0, c0) < 0.0 ? -1.0 : 1.0);
}
