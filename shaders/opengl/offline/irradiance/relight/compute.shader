/** Irradiance volume: lights what each probe sees and projects it to SH L1, stored raw (irradianceOf convolves it). A workgroup per probe reads its tile of the surfel atlas (shaders/opengl/offline/irradiance/surfel.glsl) and lights each surface as the forward pass would, diffuse only, by the previous gather's grid inside the box and by the sky outside. A lamp lights what the texel covers of a surface by the mean over it; all other light is taken at the middle. A probe that sees backs on more than BACKFACE_LIMIT of its sphere is inside a wall, and is marked for the fill in sh0's alpha and in VerdictBlock. The first gather also finds the walls around each probe (findWalls, judgeWalls). */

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

/// Each probe's verdict, by its index, for the bake to read back: whether it is trusted, then its sight along X, Y and Z, ahead and behind (ProbeSight).
layout(std430, binding = SSBO_IRRADIANCE_VERDICT) writeonly buffer VerdictBlock {
    uvec4 verdicts[];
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

/// Irradiance on @p s from every light that reaches its middle: the directional ones, and those of its cell or, out of the box, all that reach out of it. The two lists take one loop, as the driver's compiler copies a light's whole math into each.
vec3 directIrradiance(Patch s) {
    uint head = uint(RELIGHT_OUTSIDE_HEAD);
    if (irradianceVolumeWeight(s.middle) > 0.0) {
        const ivec3 grid = imageSize(u_sh0);
        const ivec3 cell = clamp(ivec3((s.middle - u_ivMin) / u_ivSize * vec3(grid)), ivec3(0), grid - 1);
        head = uint(RELIGHT_CELL_HEADS) + 2u * uint(cell.x + grid.x * (cell.y + grid.y * cell.z));
    }
    const uint suns  = u_relightLights.data[RELIGHT_DIRECTIONAL_HEAD];
    const uint count = suns + u_relightLights.data[head];
    vec3 E = vec3(0.0);
    for (uint k = 0u; k < count; ++k) {
        const uint at = k < suns ? u_relightLights.data[RELIGHT_DIRECTIONAL_HEAD + 1] + k : u_relightLights.data[head + 1u] + k - suns;
        E += lightIrradiance(u_relightLights.data[at], s);
    }
    return E;
}

/// The environment's irradiance over PI at @p p around @p n: the previous gather's grid inside the box, judged where the forward pass reads it, else the sky's. On the first gather the box gives none.
vec3 indirectIrradiance(vec3 p, vec3 n) {
    if (u_hasIrradianceVolume == 1) {
        const VolumeLight volume = volumeLightAt(p, n);
        if (volume.weight > 0.0) return irradianceOf(volume, n);
    } else if (irradianceVolumeWeight(p) > 0.0) {
        return vec3(0.0);
    }
    return u_iblIntensity * (u_hasIBL == 1 ? textureLod(u_irradiance, n, 0.0).rgb : vec3(FLAT_AMBIENT));
}

/// The radiance that the sky gives a probe along @p dir.
vec3 skyRadiance(vec3 dir) {
    if (u_hasIBL == 0) return vec3(0.0);
    // At the level whose texel is a surfel's, as level 0 would point-sample a sun that a surfel covers many texels of.
    const float level = log2(float(textureSize(u_envCube, 0).x) / float(u_faceSize));
    return textureLod(u_envCube, dir, max(level, 0.0)).rgb * u_iblIntensity;
}

/// The radiance that the probe at @p probe sees along @p dir, through @p face, from @p s.
vec3 radiance(Surfel s, vec3 probe, vec3 dir, int face) {
    if (s.distance <  0.0) return s.emission;
    if (s.distance == 0.0) return s.emission + skyRadiance(dir);
    Patch seen = patchAlong(probe, dir, face, s.distance, s.normal);
    vec3  E    = directIrradiance(seen) / PI + indirectIrradiance(seen.middle, s.normal) * s.ao;
    return s.emission + s.bounce * E;
}

shared vec3 s_sh0[GROUP];
shared vec3 s_sh1[GROUP];
shared vec3 s_sh2[GROUP];
shared vec3 s_sh3[GROUP];
shared vec2 s_back[GROUP];  // x the solid angle facing away, y the solid angle read.

const float ROUNDING    = 1.0 / 255.0;  ///< How far behind a neighbor a wall still counts as at it, a step of what probeWalls gives: one that the neighbor lies on may fall on either side of it.
const float SHARE_STEPS = 1048576.0;    ///< The steps of a share in s_held and s_open.

// Toward each neighbor, ahead along X, Y and Z and then behind: the farthest wall that a ray ends on, as the bits of its place on the way there, 0 for none. Then how much of the way's width at that wall is held back, and how much is open.
shared uint s_wall[6];
shared uint s_held[6];
shared uint s_open[6];

/// How a ray along @p dir passes the ways to the probe's neighbors, @p cellLen away: how far it comes along each per meter.
vec3 alongWays(vec3 dir, vec3 cellLen) {
    return max(abs(dir) / cellLen, vec3(1e-6));
}

/// Where on each way such a ray leaves it, half a cell beside it.
vec3 leavesWays(vec3 along) {
    const vec3 beside = 0.5 / along;
    return along * min(beside.yzx, beside.zxy);
}

/// Whether @p s, which a ray ended on, is a wall across an axis. A floor that a level ray comes down on is none, and the back of a surface has no normal.
bool isWall(Surfel s, int axis) {
    return s.distance > 0.0 && abs(s.normal[axis]) > 0.5;
}

/// Counts a ray's end among the walls on the ways that it is still beside.
void findWalls(Surfel s, vec3 dir, vec3 cellLen) {
    const vec3 along  = alongWays(dir, cellLen);
    const vec3 leaves = leavesWays(along);
    for (int axis = 0; axis < 3; ++axis) {
        const int   side  = dir[axis] > 0.0 ? axis : axis + 3;
        const float place = s.distance * along[axis];
        if (isWall(s, axis) && place <= min(leaves[axis], 1.0 + ROUNDING)) atomicMax(s_wall[side], floatBitsToUint(place));
    }
}

/// Counts the part of each way's width that a ray of @p solidAngle stands for, at the wall found there, as held back or as open.
void judgeWalls(Surfel s, vec3 dir, float solidAngle, vec3 cellLen) {
    if (s.distance < 0.0) return;
    const vec3 along  = alongWays(dir, cellLen);
    const vec3 leaves = leavesWays(along);
    for (int axis = 0; axis < 3; ++axis) {
        const int   side = dir[axis] > 0.0 ? axis : axis + 3;
        const float wall = uintBitsToFloat(s_wall[side]);
        if (wall == 0.0 || leaves[axis] < wall) continue;
        const uint part = uint(SHARE_STEPS * solidAngle * wall * wall / (along[axis] * along[axis] * along[axis] * cellLen.x * cellLen.y * cellLen.z));
        if (s.distance == 0.0 || s.distance * along[axis] > wall) atomicAdd(s_open[side], part);
        else if (isWall(s, axis))                                 atomicAdd(s_held[side], part);
    }
}

/// What the probe sees toward the neighbor at @p side: where the farthest wall stands, as a share of the way, and how much of the way is held back.
vec2 sight(int side) {
    const float held = float(s_held[side]);
    return vec2(uintBitsToFloat(s_wall[side]), held / max(held + float(s_open[side]), 1.0));
}

/// The ray through texel @p t of a probe's tile, and in w the solid angle that it stands for.
vec4 rayOf(int t) {
    const int   size = u_faceSize;
    const float step = 2.0 / float(size);
    const float x0   = -1.0 + step * float(t % size);
    const float y0   = -1.0 + step * float((t / size) % size);
    const float x1   = x0 + step;
    const float y1   = y0 + step;
    // The texel's solid angle, exactly: four corner areas.
    const float solidAngle = cornerArea(x0, y0) - cornerArea(x0, y1) - cornerArea(x1, y0) + cornerArea(x1, y1);
    return vec4(normalize(u_faceToWorld[t / (size * size)] * vec3(x0 + 0.5 * step, y0 + 0.5 * step, -1.0)), solidAngle);
}

/// What that ray of @p probe ends on.
Surfel surfelOf(int probe, int t) {
    const int   size = u_faceSize;
    const ivec2 tile = ivec2((probe % u_tilesPerRow) * 6 * size, (probe / u_tilesPerRow) * size);
    return unpackSurfel(texelFetch(u_surfels, tile + ivec2(t / (size * size) * size + t % size, (t / size) % size), 0));
}

void main() {
    const uint  tid   = gl_LocalInvocationID.x;
    const int   probe = int(gl_WorkGroupID.x);
    const ivec3 grid  = imageSize(u_sh0);
    const ivec3 cell  = ivec3(probe % grid.x, (probe / grid.x) % grid.y, probe / (grid.x * grid.y));
    // At its cell's center, as GLIrradianceBaker places it (probePosition).
    const vec3  at    = u_ivMin + u_ivSize * (vec3(cell) + 0.5) / vec3(grid);

    const bool first = u_hasIrradianceVolume == 0;
    if (tid < 6u) {
        s_wall[tid] = 0u;
        s_held[tid] = 0u;
        s_open[tid] = 0u;
    }
    barrier();

    vec3 sh0  = vec3(0.0);
    vec3 sh1  = vec3(0.0);
    vec3 sh2  = vec3(0.0);
    vec3 sh3  = vec3(0.0);
    vec2 back = vec2(0.0);

    const vec3 cellLen = u_ivSize / vec3(grid);
    const int  texels  = 6 * u_faceSize * u_faceSize;
    for (int t = int(tid); t < texels; t += int(GROUP)) {
        const vec4   ray = rayOf(t);
        const vec3   d   = ray.xyz;
        const float  w   = ray.w;
        const Surfel s   = surfelOf(probe, t);
        const vec3   L   = radiance(s, at, d, t / (u_faceSize * u_faceSize));
        sh0  += L * (SH_Y0 * w);
        sh1  += L * (SH_Y1 * d.y * w);
        sh2  += L * (SH_Y1 * d.z * w);
        sh3  += L * (SH_Y1 * d.x * w);
        back += vec2(s.distance < 0.0 ? w : 0.0, w);
        if (first) findWalls(s, d, cellLen);
    }
    if (first) {
        barrier();
        for (int t = int(tid); t < texels; t += int(GROUP)) {
            const vec4 ray = rayOf(t);
            judgeWalls(surfelOf(probe, t), ray.xyz, ray.w, cellLen);
        }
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
    imageStore(u_sh1, cell, vec4(s_sh1[0], 1.0));
    imageStore(u_sh2, cell, vec4(s_sh2[0], 1.0));
    imageStore(u_sh3, cell, vec4(s_sh3[0], 1.0));
    if (!first) return;

    u_verdicts.verdicts[probe] = uvec4(
        uint(trusted),
        packUnorm4x8(vec4(sight(0), sight(3))),
        packUnorm4x8(vec4(sight(1), sight(4))),
        packUnorm4x8(vec4(sight(2), sight(5)))
    );
}
