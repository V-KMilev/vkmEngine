/** The nearest see-through surface at each pixel, which parts the particles: those behind it are drawn before it, and the rest after it. */

layout(binding = PARTICLE_SLOT_SEE_THROUGH) uniform sampler2D u_seeThroughDepth;  ///< Of the scene's size. Read unless u_shown is PARTICLES_ALL.

uniform int u_shown;  ///< GLParticlePass::Shown (PARTICLES_*), which side of the surface the draw shows.

/// The window depth of the nearest see-through surface at @p pixel of a target of @p size, FAR_DEPTH where there is none.
float seeThroughDepth(vec2 pixel, vec2 size) {
    if (u_shown == PARTICLES_ALL) return FAR_DEPTH;
    return texelFetch(u_seeThroughDepth, ivec2(pixel * vec2(textureSize(u_seeThroughDepth, 0)) / size), 0).r;
}
