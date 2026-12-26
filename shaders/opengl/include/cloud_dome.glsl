/** The dome of the clouds: a map of the half sphere over the eye that says for each direction how the clouds there are lit and what shines through them (GLClouds). */

/// The dome's place of the unit direction @p dir, which points above the horizon: an octahedron's upper half laid flat, turned so that the horizon is the map's edge.
vec2 domeUv(vec3 dir) {
    vec2 p = dir.xz / (abs(dir.x) + abs(dir.y) + abs(dir.z));
    return vec2(p.x + p.y, p.x - p.y) * 0.5 + 0.5;
}

/// The inverse of domeUv.
vec3 domeDir(vec2 uv) {
    vec2 q = uv * 2.0 - 1.0;
    vec2 p = 0.5 * vec2(q.x + q.y, q.x - q.y);
    return normalize(vec3(p.x, max(1.0 - abs(p.x) - abs(p.y), 0.0), p.y));
}

/// How far along @p dir, at or above the horizon, the height @p height over the ground is met. The planet falls away under a far cloud.
float distanceToHeight(vec3 dir, float height) {
    float rise = ATMOSPHERE_PLANET_RADIUS * dir.y;
    float far  = height * (2.0 * ATMOSPHERE_PLANET_RADIUS + height);
    return far / (rise + sqrt(rise * rise + far));
}
