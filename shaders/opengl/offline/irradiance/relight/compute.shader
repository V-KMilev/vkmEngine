/** Irradiance volume: lights what each probe sees and projects it to SH L1, stored raw (sampleIrradianceVolume convolves it). A workgroup per probe reads its tile of the surfel atlas (shaders/opengl/offline/irradiance/surfel.glsl) and lights each surface as the forward pass would, diffuse only, by the previous gather's grid inside the box and by the sky outside. A lamp lights what the texel covers of a surface by the mean over it; all other light is taken at the middle. A probe that sees backs on more than BACKFACE_LIMIT of its sphere is inside a wall, and is marked for the fill in sh0's alpha and in VerdictBlock. */

layout(local_size_x = 256) in;

#include "constants.glsl"
#include "sh_l1.glsl"  // SH_Y0, SH_Y1
#include "lights.glsl"
#include "shadows.glsl"
#include "ambient.glsl"
#include "../surfel.glsl"

layout(binding = RELIGHT_SLOT_SURFELS) uniform usampler2D u_surfels;
layout(binding = IBL_SLOT_ENV_CUBE)    uniform samplerCube u_envCube;

/// The lights each surfel reads, by where it is (GLIrradianceBaker::listLights): a count and a beginning for the directional lights, for the lights reaching out of the box, then for each probe cell, X fastest; then the index lists.
layout(std430, binding = SSBO_RELIGHT_LIGHTS) readonly buffer RelightLightBlock {
    uint data[];
} u_relightLights;

/// Each probe's verdict, by its index, for the bake to read back.
layout(std430, binding = SSBO_IRRADIANCE_VERDICT) writeonly buffer VerdictBlock {
    uint verdicts[];
} u_verdicts;

layout(binding = 0, rgba16f) uniform writeonly image3D u_sh0;
layout(binding = 1, rgba16f) uniform writeonly image3D u_sh1;
layout(binding = 2, rgba16f) uniform writeonly image3D u_sh2;
layout(binding = 3, rgba16f) uniform writeonly image3D u_sh3;

// The probes' box is irradiance_volume.glsl's, set with no fade. On the first gather u_hasIrradianceVolume is 0.
uniform int  u_faceSize;        ///< Texels along a tile face's edge.
uniform int  u_tilesPerRow;     ///< Probe tiles along the atlas's width, six faces each.
uniform mat3 u_faceToWorld[6];  ///< A face's view frame: (x, y, -1) through it, in world space.

const float BACKFACE_LIMIT = 0.25;  ///< The share of the sphere seeing backs past which a probe is inside geometry.
const float GRAZING        = 0.1;   ///< The cosine to a surface below which its patches grow no longer.
const uint  GROUP          = gl_WorkGroupSize.x;

/// The solid angle that a face's square from the center to (x, y) subtends, in face units of -1..1.
float cornerArea(float x, float y) {
    return atan(x * y, sqrt(x * x + y * y + 1.0));
}

/// What a surfel stands for: the parallelogram that its texel covers on its surface.
struct Patch {
    vec3 middle;
    vec3 normal;
    vec3 rising;   ///< Half of a diagonal.
    vec3 falling;  ///< Half of the other.
};

/// The patch that the probe at @p probe sees along @p dir, through @p face, at @p distance.
Patch patchAlong(vec3 probe, vec3 dir, int face, float distance, vec3 normal) {
    const vec3 right = u_faceToWorld[face][0];
    const vec3 up    = u_faceToWorld[face][1];
    // Half the texel's width there, square to the face's axis. cross(normal, cross(v, dir)) / dot(dir, normal) is v slid along the ray onto the surface.
    const float halfWidth = distance * -dot(dir, u_faceToWorld[face][2]) / float(u_faceSize);
    const float slide     = halfWidth / min(dot(dir, normal), -GRAZING);
    return Patch(
        probe + dir * distance,
        normal,
        slide * cross(normal, cross(right + up, dir)),
        slide * cross(normal, cross(right - up, dir))
    );
}

/// The solid angle that @p s fills from @p lamp, by its triangles abc and acd (Van Oosterom and Strackee 1983).
float solidAngle(Patch s, vec3 lamp) {
    const vec3  ray     = s.middle - lamp;
    const vec3  a       = ray - s.rising;
    const vec3  b       = ray + s.falling;
    const vec3  c       = ray + s.rising;
    const vec3  d       = ray - s.falling;
    const float farA    = length(a);
    const float farC    = length(c);
    const float across  = farA * farC + dot(a, c);
    const vec3  between = farC * a + farA * c;
    const float volume  = 2.0 * dot(ray, cross(s.rising, s.falling));
    const float abc     = across * length(b) + dot(between, b);
    const float acd     = across * length(d) + dot(between, d);
    // A triangle's is 2 atan(volume / its divisor). The two arctangents are added as one.
    return 2.0 * atan(abs(volume * (abc + acd)), abc * acd - volume * volume);
}

/// The share of a patch's light that a spot's cone lets through: from the spot, the two are round caps that overlap (Oat and Sander 2007). The patch fills @p solid, its middle at the cosine @p cosOff off the cone's axis. The cone is as large as the light it lets through.
float coneShare(Light light, float solid, float cosOff) {
    // Both as shares of a hemisphere: a cap's is 1 - cos(its radius).
    const float seen  = solid / (2.0 * PI);
    const float cone  = max(1.0 + (light.spot.y - 2.0 / 3.0) / light.spot.x, 0.0);
    const float small = acos(1.0 - min(seen, cone));
    const float large = acos(1.0 - max(seen, cone));
    const float apart = acos(clamp(cosOff, -1.0, 1.0));
    return min(cone / max(seen, 1e-12), 1.0) * (1.0 - smoothstep(large - small, large + small + 1e-4, apart));
}

/// Irradiance on @p s from light @p i. A lamp's inverse square, cosine and cone are the mean over @p s. Its reach and every shadow are read at the middle, in one compare, as @p s is far wider than a shadow's texels.
vec3 lightIrradiance(uint i, Patch s) {
    Light light = u_lights.lights[i];
    int   type  = int(light.position.w);
    vec3  color = light.color.xyz * light.color.w;

    if (type == LIGHT_DIRECTIONAL) {
        const float ndotl = dot(s.normal, -light.direction.xyz);
        if (ndotl <= 0.0) return vec3(0.0);
        if (int(light.spot.w) >= 0) color *= sample2DSlot(u_shadow.csmBase, s.middle, s.normal, ndotl, false);
        return color * ndotl;
    }

    const vec3  toLamp = light.position.xyz - s.middle;
    const float dist   = length(toLamp);
    float       atten  = distanceWindow(dist, light.direction.w);
    if (atten <= 0.0 || dot(s.normal, toLamp) <= 0.0) return vec3(0.0);
    const float solid = solidAngle(s, light.position.xyz);
    const float area  = 2.0 * length(cross(s.rising, s.falling));
    if (type == LIGHT_SPOT) atten *= coneShare(light, solid, dot(light.direction.xyz, -toLamp) / max(dist, 1e-4));
    if (int(light.spot.w) >= 0) atten *= sampleCube(light, s.middle, s.normal, dot(s.normal, toLamp) / max(dist, 1e-4), false);
    return color * atten * solid / max(area, 1e-12);
}

/// Irradiance on @p s from the @p count lights listed from @p first.
vec3 listIrradiance(uint first, uint count, Patch s) {
    vec3 E = vec3(0.0);
    for (uint k = 0u; k < count; ++k) E += lightIrradiance(u_relightLights.data[first + k], s);
    return E;
}

/// Irradiance on @p s from every light that reaches its middle.
vec3 directIrradiance(Patch s) {
    const uint suns    = uint(RELIGHT_DIRECTIONAL_HEAD);
    const uint outside = uint(RELIGHT_OUTSIDE_HEAD);
    vec3 E = listIrradiance(u_relightLights.data[suns + 1u], u_relightLights.data[suns], s);
    if (irradianceVolumeWeight(s.middle) <= 0.0) {
        return E + listIrradiance(u_relightLights.data[outside + 1u], u_relightLights.data[outside], s);
    }
    const ivec3 grid = imageSize(u_sh0);
    const ivec3 cell = clamp(ivec3((s.middle - u_ivMin) / u_ivSize * vec3(grid)), ivec3(0), grid - 1);
    const uint  head = uint(RELIGHT_CELL_HEADS) + 2u * uint(cell.x + grid.x * (cell.y + grid.y * cell.z));
    return E + listIrradiance(u_relightLights.data[head + 1u], u_relightLights.data[head], s);
}

/// The environment's irradiance over PI at @p p around @p n: the previous gather's grid inside the box, judged where the forward pass reads it, else the sky's. On the first gather the box gives none.
vec3 indirectIrradiance(vec3 p, vec3 n) {
    if (u_hasIrradianceVolume == 1) {
        const vec3 lookup = irradianceVolumeLookup(p, n);
        if (irradianceVolumeWeight(lookup) > 0.0) return irradianceVolumeAt(lookup, n);
    } else if (irradianceVolumeWeight(p) > 0.0) {
        return vec3(0.0);
    }
    return u_iblIntensity * (u_hasIBL == 1 ? textureLod(u_irradiance, n, 0.0).rgb : vec3(FLAT_AMBIENT));
}

/// The radiance that the probe at @p probe sees along @p dir, through @p face, from @p texel, and whether it sees a back.
vec3 radiance(uvec4 texel, vec3 probe, vec3 dir, int face, out bool back) {
    back = false;
    if (surfelIsSky(texel)) {
        if (u_hasIBL == 1) {
            // At the level whose texel is a surfel's, as level 0 would point-sample a sun that a surfel covers many texels of.
            const float level = log2(float(textureSize(u_envCube, 0).x) / float(u_faceSize));
            return textureLod(u_envCube, dir, max(level, 0.0)).rgb;
        }
        return vec3(0.0);
    }

    Surfel s = unpackSurfel(texel);
    if (s.distance < 0.0) {
        back = true;
        return vec3(0.0);
    }
    Patch seen = patchAlong(probe, dir, face, s.distance, s.normal);
    vec3  E    = directIrradiance(seen) / PI + indirectIrradiance(seen.middle, s.normal) * s.ao;
    return s.emission + s.bounce * E;
}

shared vec3 s_sh0[GROUP];
shared vec3 s_sh1[GROUP];
shared vec3 s_sh2[GROUP];
shared vec3 s_sh3[GROUP];
shared vec2 s_back[GROUP];  // x the solid angle facing away, y the solid angle read.

void main() {
    const uint  tid   = gl_LocalInvocationID.x;
    const int   probe = int(gl_WorkGroupID.x);
    const ivec3 grid  = imageSize(u_sh0);
    const ivec3 cell  = ivec3(probe % grid.x, (probe / grid.x) % grid.y, probe / (grid.x * grid.y));
    // At its cell's center, as GLIrradianceBaker places it (probePosition).
    const vec3  at    = u_ivMin + u_ivSize * (vec3(cell) + 0.5) / vec3(grid);

    const int   size   = u_faceSize;
    const float step   = 2.0 / float(size);
    const ivec2 tile   = ivec2((probe % u_tilesPerRow) * 6 * size, (probe / u_tilesPerRow) * size);

    vec3 sh0  = vec3(0.0);
    vec3 sh1  = vec3(0.0);
    vec3 sh2  = vec3(0.0);
    vec3 sh3  = vec3(0.0);
    vec2 back = vec2(0.0);

    for (int t = int(tid); t < 6 * size * size; t += int(GROUP)) {
        const int   face = t / (size * size);
        const int   i    = t % size;
        const int   j    = (t / size) % size;
        const float x0   = -1.0 + step * float(i);
        const float y0   = -1.0 + step * float(j);
        const float x1   = x0 + step;
        const float y1   = y0 + step;
        // The texel's solid angle, exactly: four corner areas.
        float w = cornerArea(x0, y0) - cornerArea(x0, y1) - cornerArea(x1, y0) + cornerArea(x1, y1);
        vec3  d = normalize(u_faceToWorld[face] * vec3(x0 + 0.5 * step, y0 + 0.5 * step, -1.0));

        bool  isBack;
        uvec4 texel = texelFetch(u_surfels, tile + ivec2(face * size + i, j), 0);
        vec3  L     = radiance(texel, at, d, face, isBack);
        sh0  += L * (SH_Y0 * w);
        sh1  += L * (SH_Y1 * d.y * w);
        sh2  += L * (SH_Y1 * d.z * w);
        sh3  += L * (SH_Y1 * d.x * w);
        back += vec2(isBack ? w : 0.0, w);
    }

    s_sh0[tid]  = sh0;
    s_sh1[tid]  = sh1;
    s_sh2[tid]  = sh2;
    s_sh3[tid]  = sh3;
    s_back[tid] = back;
    barrier();
    for (uint stride = GROUP / 2u; stride > 0u; stride >>= 1u) {
        if (tid < stride) {
            s_sh0[tid]  += s_sh0[tid + stride];
            s_sh1[tid]  += s_sh1[tid + stride];
            s_sh2[tid]  += s_sh2[tid + stride];
            s_sh3[tid]  += s_sh3[tid + stride];
            s_back[tid] += s_back[tid + stride];
        }
        barrier();
    }
    if (tid != 0u) return;

    float trusted = (s_back[0].x / s_back[0].y) < BACKFACE_LIMIT ? 1.0 : 0.0;
    imageStore(u_sh0, cell, vec4(s_sh0[0], trusted));
    u_verdicts.verdicts[probe] = uint(trusted);
    imageStore(u_sh1, cell, vec4(s_sh1[0], 1.0));
    imageStore(u_sh2, cell, vec4(s_sh2[0], 1.0));
    imageStore(u_sh3, cell, vec4(s_sh3[0], 1.0));
}
