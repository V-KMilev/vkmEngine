/** The depth and G-buffer prepass: a view-space normal, and which decals land on the surface. Alpha-masked geometry skips the prepass, so there is no cutout here. */
in vec3 vViewNormal;
flat in uint vFade;
flat in uint vLandsOn;

layout(location = OUT_GBUFFER) out vec2 gbuffer;

#include "scene_gbuffer.glsl"
#include "../fade.glsl"

void main() {
    fadeCover(vFade);
    // A double-sided material's back face faces the other way.
    vec3 n = normalize(vViewNormal);
    gbuffer = gbufferOf(gl_FrontFacing ? n : -n, vLandsOn);
}
