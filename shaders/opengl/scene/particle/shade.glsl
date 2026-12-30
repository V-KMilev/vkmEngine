/** What a particle fragment writes: its color emitted (additive) or lit (alpha) and fogged at its own depth, or the scene behind it bent (distortion). Every write is premultiplied and blended over what is there: a lit one covers by its opacity, the reflection inputs too, an emitting one covers nothing, and a bending one leaves the inputs be. */

#include "fragment_fog.glsl"
#include "depth.glsl"
#include "see_through.glsl"

layout(binding = POST_SLOT_SCENE_DEPTH) uniform sampler2D u_sceneDepth;  ///< A copy of the scene's depth.
layout(binding = POST_SLOT_SCENE_COLOR) uniform sampler2D u_sceneColor;  ///< Read while distorting.
layout(binding = PARTICLE_SLOT_SPRITE) uniform sampler2DArray u_sprite;  ///< Read while u_textured.
uniform int u_spriteLayer;

uniform int u_blend;     ///< ParticleBlend (PARTICLE_*), how the run being drawn blends.
uniform int u_textured;  ///< 1 while the run shows a texture, 0 for the soft shape.

in float vCovered;  ///< coveredWay before it.

/// How much shows at @p reach out from the middle, 1 the edge: softness 1 fades over the whole way, 0 keeps a thin anti-aliased rim.
float edgeFalloff(float softness, float reach) {
    return 1.0 - smoothstep(1.0 - max(softness, 0.04), 1.0, reach);
}

/// A distortion texture's texel as the way it bends, x and y in its own frame, held in red and green.
vec2 bendOf(vec4 texel) {
    return texel.rg * 2.0 - 1.0;
}

/// @p bend held to PARTICLE_BEND_REACH long, as far as the pass copies the scene around a bend.
vec2 heldBend(vec2 bend) {
    return bend * min(1.0, PARTICLE_BEND_REACH / max(length(bend), 1e-6));
}

layout(location = OUT_COLOR)          out vec4 FragColor;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV)    out vec4 ReflectEnv;

/// Whether this draw shows the fragment, by the side of the see-through surface it lies on. A fragment that another draw shows goes before it costs anything.
bool shownHere() {
    float surface = seeThroughDepth(gl_FragCoord.xy, u_camera.viewport);
    bool  behind  = fartherDepth(gl_FragCoord.z, surface) != surface;
    return behind == (u_shown == PARTICLES_BEHIND);
}

/// How much of the particle shows (Lorach 2007): it fades over @p size where the scene behind comes near, and over half a meter from the near plane. Not on the viewmodel layer, whose squashed depth would fade it to nothing.
float softFade(float size, bool viewmodel) {
    if (viewmodel) return 1.0;
    float sceneDepth = texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    float sceneView  = linearSceneDepth(sceneDepth, u_camera.invProjection);
    float ownView    = linearSceneDepth(gl_FragCoord.z, u_camera.invProjection);
    return clamp((sceneView - ownView) / max(size, 1e-3), 0.0, 1.0)
        * clamp((ownView - u_camera.zNear) / 0.5, 0.0, 1.0);
}

/// Writes @p rgb at @p alpha, fogged: an emitting particle's light only fades through the fog, a lit one takes the fog's light as a surface does.
void writeParticle(vec3 rgb, float alpha) {
    if (alpha == 0.0) discard;
    vec4  fog    = fragmentFog(vCovered);
    bool  emits  = u_blend == PARTICLE_ADDITIVE;
    float covers = emits ? 0.0 : alpha;
    FragColor     = vec4((rgb * fog.a + (emits ? vec3(0.0) : fog.rgb)) * alpha, covers);
    ReflectWeight = vec4(0.0, 0.0, 0.0, covers);
    ReflectEnv    = vec4(0.0, 0.0, 0.0, covers);
}

/// Writes the scene behind, read @p offset away (in the view's right and up, as a share of its height), at @p alpha. A textured bend's alpha is as strong as its @p lean, so that where its texture is flat it writes nothing over a bend drawn before.
void writeBent(vec2 lean, vec2 offset, float alpha) {
    float covers = alpha * (u_textured == 1 ? min(length(lean), 1.0) : 1.0);
    if (covers == 0.0) discard;
    vec2  size   = vec2(textureSize(u_sceneColor, 0));
    vec2  uv     = (gl_FragCoord.xy + offset * size.y) / size;
    FragColor     = vec4(texture(u_sceneColor, clamp(uv, 0.0, 1.0)).rgb * covers, covers);
    ReflectWeight = vec4(0.0);
    ReflectEnv    = vec4(0.0);
}
