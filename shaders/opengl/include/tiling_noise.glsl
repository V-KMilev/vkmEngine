/** Noise that repeats, so that a texture of it tiles: @p cells is how many of its cells one tile holds along each axis. */

float noiseHash(ivec3 cell) {
    uvec3 v = uvec3(cell) * uvec3(1597334677u, 3812015801u, 2798796415u);
    return float((v.x ^ v.y ^ v.z) * 1597334677u) / 4294967295.0;
}

vec3 noiseHash3(ivec3 cell) {
    uvec3 v = uvec3(cell) * uvec3(1597334677u, 3812015801u, 2798796415u);
    return vec3((v.x ^ v.y ^ v.z) * uvec3(1597334677u, 3812015801u, 2798796415u)) / 4294967295.0;
}

ivec3 tiled(ivec3 cell, int cells) {
    return ivec3(mod(vec3(cell), float(cells)));
}

/// Smooth value noise at @p p, in cells: 0 to 1.
float valueNoise(vec3 p, int cells) {
    ivec3 i = ivec3(floor(p));
    vec3  f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec4 near = vec4(0.0);
    vec4 far  = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        ivec3 corner = i + ivec3(k & 1, k >> 1, 0);
        near[k] = noiseHash(tiled(corner, cells));
        far[k]  = noiseHash(tiled(corner + ivec3(0, 0, 1), cells));
    }
    vec4 c = mix(near, far, f.z);
    return mix(mix(c.x, c.y, f.x), mix(c.z, c.w, f.x), f.y);
}

/// Worley's noise at @p p, in cells: 1 on a cell's point, down to 0 a cell away from the nearest.
float worleyNoise(vec3 p, int cells) {
    ivec3 i = ivec3(floor(p));
    vec3  f = fract(p);
    float nearest = 1.0;
    for (int k = 0; k < 27; ++k) {
        ivec3 cell = ivec3(k % 3, (k / 3) % 3, k / 9) - 1;
        vec3  to   = vec3(cell) + noiseHash3(tiled(i + cell, cells)) - f;
        nearest = min(nearest, dot(to, to));
    }
    return 1.0 - sqrt(nearest);
}
