/** A projected decal: each covered pixel's world position, from depth, is cut to the decal's unit box, whose XY is the UV, and lit diffusely as the surface under it. It fades where the surface turns from the projector and over the last fifth of each half of the box's depth. */

#include "constants.glsl"
#include "scene_gbuffer.glsl"
#include "scene_ao.glsl"
#include "depth.glsl"
#include "camera.glsl"
#include "cluster_grid.glsl"  // the cluster's lights
#include "shadows.glsl"       // each light's shadow
#include "fog.glsl"           // fogAt
#include "ambient.glsl"       // ambientAt
#include "material.glsl"      // u_material, mapAt

out vec4 FragColor;

layout(binding = MATERIAL_SLOT_ALBEDO)    uniform sampler2DArray u_decalAlbedo;  ///< The albedo map, rgb and alpha, if any.
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = POST_SLOT_SKY_SHUT)      uniform sampler2D u_skyShut;           ///< output.glsl's SkyShut.

uniform mat4 u_invModel;  ///< World to decal local.

uniform vec3  u_projDir;      ///< The direction the decal projects along, its forward, in world space.
uniform vec4  u_tint;         ///< The decal's own color and opacity, times its material's albedo.
uniform float u_angleFade;

void main() {
    vec2  uv = gl_FragCoord.xy / u_camera.viewport;
    float d  = texture(u_sceneDepth, uv).r;
    if (isFarDepth(d)) discard;
    // A viewmodel's squashed depth reads back as a point at the eye, which a box there would paint.
    if (inViewmodelBand(d)) discard;

    vec3 worldPos = worldPosFromDepth(uv, d, u_camera.invViewProjection);

    vec3 local = (u_invModel * vec4(worldPos, 1.0)).xyz;
    if (any(greaterThan(abs(local), vec3(0.5)))) discard;

    vec3 viewN  = sceneNormalAt(uv);
    vec3 worldN = normalize(mat3(u_camera.invView) * viewN);

    float facing = dot(worldN, -u_projDir);
    float ends   = 1.0 - smoothstep(0.4, 0.5, abs(local.z));
    float fade   = smoothstep(0.0, max(u_angleFade, 1e-3), facing) * ends;
    if (fade <= 0.0) discard;

    // Each light of its cluster, diffusely, shadowed by the geometric normal the G-buffer holds.
    float viewDepth = linearizeViewDepth(d, u_camera.invProjection);
    int   ci        = clusterIndex(uv, viewDepth, u_camera.zNear, u_camera.zFar);
    vec3  direct    = vec3(0.0);
    for (int i = nextLight(ci, 0); i < u_lights.lightCount; i = nextLight(ci, i + 1)) {
        Light light    = u_lights.lights[i];
        vec3  lightCol = light.color.xyz * light.color.w;
        int   type     = int(light.position.w);

        vec3  L;
        float atten = punctualAttenuation(light, type, worldPos, L);
        float ndotl = dot(worldN, L);
        if (atten <= 0.0 || ndotl <= 0.0) continue;
        const int shadowType = shadowTypeOf(light, type);
        const int slot       = int(light.spot.w);
        atten *= surfaceShadow(shadowType, slot, worldPos, worldN, ndotl, 1.0);
        direct += lightCol * atten * ndotl / PI;
    }

    // Lambertian; irradiance is stored over PI.
    vec4 decal = u_material.albedo * u_tint;
    if (hasTex(MATERIAL_SLOT_ALBEDO)) decal *= texture(u_decalAlbedo, mapAt(MATERIAL_SLOT_ALBEDO, local.xy + 0.5));
    // The environment as the forward pass takes it for the surface beneath, by the G-buffer's geometric normal.
    const ProbeLight probes      = probeLight(worldPos, worldN);
    const Ambient    environment = ambientAt(worldPos, worldN, worldN, probes);
    const float      texelSky    = 1.0 - texture(u_skyShut, uv).r;
    const float      ao          = min(aoAt(uv), bakedSkyVisibility(texelSky, probes, environment.inVolume));
    vec3 ambient = environment.irradiance * multiBounceOcclusion(ao, decal.rgb);
    vec3 lit     = decal.rgb * (direct + ambient);

    // The fog the forward pass gave the surface beneath, at the same depth.
    vec4 fog = fogAt(uv, viewDepth);
    FragColor = vec4(lit * fog.a + fog.rgb, decal.a * fade);
}
