/** The half-resolution particles over the scene, premultiplied, blended as one more particle. A pixel takes the bilinear blend of the four texels round it or, across a silhouette, the texel nearest its depth, so that a particle neither bleeds onto the surface in front nor leaves a gap (Bavoil's nearest-depth upsampling). The edge of a see-through surface that parts the particles is a silhouette too. */

#include "camera.glsl"
#include "depth.glsl"
#include "../see_through.glsl"

layout(binding = POST_SLOT_SCENE_DEPTH)     uniform sampler2D u_sceneDepth;  ///< The full-resolution copy.
layout(binding = PARTICLE_SLOT_HALF_COLOR) uniform sampler2D u_particles;    ///< Premultiplied.
layout(binding = PARTICLE_SLOT_HALF_DEPTH) uniform sampler2D u_halfDepth;    ///< What they were drawn over.

layout(location = OUT_COLOR)          out vec4 FragColor;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV)    out vec4 ReflectEnv;

const float EDGE = 0.1;  ///< A texel further in depth than this share of the pixel's own lies across an edge.

/// View depth of the nearest see-through surface at @p pixel of a target of @p size.
float surfaceAt(vec2 pixel, vec2 size) {
    return linearSceneDepth(seeThroughDepth(pixel, size), u_camera.invProjection);
}

void main() {
    const float drawn = texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    const float own   = linearSceneDepth(drawn, u_camera.invProjection);
    const float pane  = surfaceAt(gl_FragCoord.xy, vec2(textureSize(u_sceneDepth, 0)));
    const vec2  at    = gl_FragCoord.xy * 0.5 - 0.5;
    const ivec2 base  = ivec2(floor(at));
    const vec2  f     = at - vec2(base);
    const ivec2 last  = textureSize(u_particles, 0) - 1;

    vec4  blended = vec4(0.0);
    vec4  nearest = vec4(0.0);
    float closest = SKY_DEPTH * 2.0;
    bool  edge    = false;
    for (int i = 0; i < 4; ++i) {
        const ivec2 side  = ivec2(i & 1, i >> 1);
        const ivec2 texel = clamp(base + side, ivec2(0), last);
        const vec4  shown = texelFetch(u_particles, texel, 0);
        const float depth = linearSceneDepth(texelFetch(u_halfDepth, texel, 0).r, u_camera.invProjection);
        const float gap   = abs(depth - own) + abs(surfaceAt(vec2(texel) + 0.5, vec2(last + 1)) - pane);
        const vec2  w     = mix(1.0 - f, f, vec2(side));
        blended += shown * (w.x * w.y);
        edge = edge || gap > EDGE * own;
        if (gap < closest) {
            closest = gap;
            nearest = shown;
        }
    }

    const vec4 particles = edge ? nearest : blended;
    if (particles == vec4(0.0)) discard;
    FragColor     = particles;
    ReflectWeight = vec4(0.0, 0.0, 0.0, particles.a);
    ReflectEnv    = vec4(0.0, 0.0, 0.0, particles.a);
}
