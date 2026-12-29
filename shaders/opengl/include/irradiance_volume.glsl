/** The baked irradiance volume: an SH L1 probe grid over a box, for indirect diffuse (GLIrradianceVolume::bindForShading). A point takes no light through a wall that stands between two probes (ownSide). Without a volume u_hasIrradianceVolume is 0 and the grid's units may be empty, so nothing samples them. */

#include "color.glsl"
#include "constants.glsl"
#include "sh_l1.glsl"  // SH_Y*, SH_A*

layout(binding = IRRADIANCE_SLOT_SH0) uniform sampler3D u_shVolume0;
layout(binding = IRRADIANCE_SLOT_SH1) uniform sampler3D u_shVolume1;
layout(binding = IRRADIANCE_SLOT_SH2) uniform sampler3D u_shVolume2;
layout(binding = IRRADIANCE_SLOT_SH3) uniform sampler3D u_shVolume3;
uniform int   u_hasIrradianceVolume;
uniform vec3  u_ivMin;        ///< The box's least corner, in world space.
uniform vec3  u_ivSize;       ///< The box's size, in world space.
uniform float u_ivBlend;      ///< How far inside the box it fades in, in meters.

/// The walls between the probes, by the least probe of a cell, X fastest. In x, y and z how sharply they part the light of their sides on the four ways along that axis, a byte each: 0 not at all, 255 wholly (ProbeWalls). A way's two bits say on which side of the next two axes it lies. In w, a byte for each axis, where the wall stands, from 0 at the beginning of the ways to 255 at their end (wallsByCell).
layout(std430, binding = SSBO_IRRADIANCE_WALLS) readonly buffer IrradianceWallBlock {
    uvec4 cells[];
} u_irradianceWalls;

/// 0 outside the box, 1 from u_ivBlend meters inside every face.
float irradianceVolumeWeight(vec3 worldPos) {
    vec3 toMin = worldPos - u_ivMin;
    vec3 toMax = u_ivMin + u_ivSize - worldPos;
    if (any(lessThan(toMin, vec3(0.0))) || any(lessThan(toMax, vec3(0.0)))) return 0.0;
    vec3  toFace = min(toMin, toMax);
    float d      = min(min(toFace.x, toFace.y), toFace.z);
    return clamp(d / max(u_ivBlend, 1e-4), 0.0, 1.0);
}

const float SURFACE_BIAS = 0.3;  ///< In smallest cell sides.

/// Where a surface reads the volume: off it along its geometric normal @p Ng, so that a floor reads the room above it rather than the probes inside its slab (DDGI's surface bias).
vec3 irradianceVolumeLookup(vec3 worldPos, vec3 Ng) {
    vec3 cell = u_ivSize / vec3(textureSize(u_shVolume0, 0));
    return worldPos + Ng * (SURFACE_BIAS * min(cell.x, min(cell.y, cell.z)));
}

/// How sharply the walls of a cell part their sides along each axis for a point at @p inside. Of the four @p ways along one, each counts whole on its own half of the cell, then ever less to the other side.
vec3 partedAt(uvec3 ways, vec3 inside) {
    const vec3 near = smoothstep(vec3(0.0), vec3(1.0), 2.0 - 2.0 * inside);
    const vec3 far  = smoothstep(vec3(0.0), vec3(1.0), 2.0 * inside);
    const vec4 x = unpackUnorm4x8(ways.x) * vec4(near.y, far.y, near.y, far.y) * vec4(near.zz, far.zz);
    const vec4 y = unpackUnorm4x8(ways.y) * vec4(near.z, far.z, near.z, far.z) * vec4(near.xx, far.xx);
    const vec4 z = unpackUnorm4x8(ways.z) * vec4(near.x, far.x, near.x, far.x) * vec4(near.yy, far.yy);
    return vec3(max(max(x.x, x.y), max(x.z, x.w)), max(max(y.x, y.y), max(y.z, y.w)), max(max(z.x, z.y), max(z.z, z.w)));
}

/// How far @p at lies from the walls at @p place along each axis, as a share of the way to the probe on its side: less than 0 before a wall, more behind it.
vec3 fromWalls(vec3 at, vec3 place) {
    return (at - place) / mix(place, 1.0 - place, step(place, at));
}

/// A place of the world on the grid, 0 at the first probe of each axis and one more at each next.
vec3 onGrid(vec3 worldPos, ivec3 grid) {
    return clamp((worldPos - u_ivMin) / max(u_ivSize, vec3(1e-4)) * vec3(grid) - 0.5, vec3(0.0), vec3(grid - 1));
}

/// Where the samples lie for a surface at @p worldPos: at its look-up, moved within the cell so that they blend no probe from behind a wall.
vec3 ownSide(vec3 worldPos, vec3 Ng) {
    const ivec3 grid   = textureSize(u_shVolume0, 0);
    const vec3  lookup = irradianceVolumeLookup(worldPos, Ng);
    const vec3  at     = onGrid(lookup, grid);
    const ivec3 least  = min(ivec3(at), max(grid - 2, ivec3(0)));
    const uvec4 walls  = u_irradianceWalls.cells[least.x + grid.x * (least.y + grid.y * least.z)];
    if (walls.xyz == uvec3(0)) return (at + 0.5) / vec3(grid);

    // Kept off both probes, as fromWalls divides by the way to either.
    const vec3 place = clamp(unpackUnorm4x8(walls.w).xyz, 0.001, 0.999);
    // The surface's own place says on which side of a wall it reads, and it reads no nearer to the wall than it is, or a thing close to one reads through it. Its place is taken a little off it, as a wall may be as thin as paper.
    const vec3 inside  = at - vec3(least);
    const vec3 surface = onGrid(mix(worldPos, lookup, 0.1), grid) - vec3(least);
    const vec3 away    = clamp(mix(min(surface, inside), max(surface, inside), step(place, surface)), 0.0, 1.0);

    // A point counts with the ways on its own side of a wall along another axis, wherever in the cell that stands: so the wall is the middle of its axis here.
    vec3 beside = inside;
    if (int(walls.x != 0u) + int(walls.y != 0u) + int(walls.z != 0u) > 1) {
        const vec3 parted = partedAt(walls.xyz, inside);
        beside = mix(inside, 0.5 + 0.5 * fromWalls(mix(inside, away, parted), place), notEqual(parted, vec3(0.0)));
    }
    // Beside a wall each side has the light of its own probe. The two blend within the wall, and past its end ever wider, so nothing steps there.
    const vec3 parted = partedAt(walls.xyz, beside);
    const vec3 here   = mix(inside, away, parted);
    const vec3 moved  = place + (here - place) / max(max(1.0 - parted, abs(fromWalls(here, place))), 1e-4);
    return (vec3(least) + moved + 0.5) / vec3(grid);
}

/// What the volume holds for a surface, or for a point in the air: the light that comes in there, as SH L1, and how much it counts.
struct VolumeLight {
    vec3  sh0;
    vec3  sh1;
    vec3  sh2;
    vec3  sh3;
    float weight;  ///< 0 with no volume and outside its box.
};

/// The volume's light for a surface at @p worldPos of geometric normal @p Ng, zero for a point in the air. It counts where the surface lies or where it reads, so that a box fitted inside a room covers its walls, and what looks out of the box from within is in it.
VolumeLight volumeLightAt(vec3 worldPos, vec3 Ng) {
    VolumeLight light = VolumeLight(vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), 0.0);
    if (u_hasIrradianceVolume == 0) return light;
    light.weight = max(irradianceVolumeWeight(worldPos), irradianceVolumeWeight(irradianceVolumeLookup(worldPos, Ng)));
    if (light.weight <= 0.0) return light;
    const vec3 uvw = ownSide(worldPos, Ng);
    light.sh0 = texture(u_shVolume0, uvw).rgb;
    light.sh1 = texture(u_shVolume1, uvw).rgb;
    light.sh2 = texture(u_shVolume2, uvw).rgb;
    light.sh3 = texture(u_shVolume3, uvw).rgb;
    return light;
}

/// The irradiance over PI that @p light gives a normal @p n: the stored radiance convolved by the cosine lobe (Ramamoorthi), plus the zonal term that L1 predicts (ZH3, Roughton et al. 2024), which gives a surface's two sides the contrast L1 alone flattens.
vec3 irradianceOf(VolumeLight light, vec3 n) {
    vec3 E = SH_A0 * SH_Y0 * light.sh0 + SH_A1 * SH_Y1 * (n.y * light.sh1 + n.z * light.sh2 + n.x * light.sh3);

    vec3  axis  = normalize(vec3(luma(light.sh3), luma(light.sh1), luma(light.sh2)) + 1e-6);
    vec3  ratio = abs(light.sh3 * axis.x + light.sh1 * axis.y + light.sh2 * axis.z) / max(light.sh0, vec3(1e-6));
    vec3  zh3   = light.sh0 * (0.08 * ratio + 0.6 * ratio * ratio);
    float fz    = dot(axis, n);
    E += SH_A2 * zh3 * (SH_Y20 * (3.0 * fz * fz - 1.0));
    return max(E, vec3(0.0)) / PI;
}
