/** What the scene's light and the drawn sky share of the night, so that the two agree. */

// SKY_TWILIGHT, the half-width of the twilight band in sine of elevation, comes from the prelude.

/// 0 in daylight, 1 once the sun is well below the horizon, cross-faded through twilight.
float skyNightFactor(vec3 sunDir) {
    return 1.0 - smoothstep(-SKY_TWILIGHT, SKY_TWILIGHT, sunDir.y);
}

/// How visible the stars are, from the sun's elevation FIRST to ALL (nautical twilight).
float skyStarFactor(vec3 sunDir) {
    const float FIRST = sin(radians(-4.0));
    const float ALL   = sin(radians(-12.0));
    return 1.0 - smoothstep(ALL, FIRST, sunDir.y);
}

/// What night adds to the sky along @p dir, by @p night (skyNightFactor): the skyglow floor @p nightRadiance, and a halo of radiance @p moonHalo around the moon at @p moonDir.
vec3 skyNightGlow(vec3 dir, vec3 moonDir, vec3 nightRadiance, float moonHalo, float night) {
    // cos^64 halves the halo 8 degrees from the moon.
    float halo = pow(max(dot(dir, moonDir), 0.0), 64.0);
    return night * (nightRadiance + moonHalo * halo * vec3(0.8, 0.85, 1.0));
}

/// hash33 (Dave Hoskins): three decorrelated values in [0,1) from a cell index.
vec3 skyHash33(vec3 c) {
    vec3 p = fract(c * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

/// A procedural star field along @p dir, as radiance: direction space is diced into cells, @p density across, and a hash decides which hold a star and where.
float skyStarField(vec3 dir, float density) {
    const float FILL  = 0.055;  ///< The share of cells that hold a star.
    // A star's Gaussian falloff in its cell.
    const float SHARP = 100.0;

    vec3 p    = dir * density;
    vec3 cell = floor(p);
    vec3 h    = skyHash33(cell);

    float gate = fract(h.x * 137.0 + h.y * 71.0 + h.z * 29.0);
    if (gate > FILL) return 0.0;

    // Kept off the cell's edge, as only its own cell is read.
    float d = length(p - (cell + 0.25 + 0.5 * h));
    float brightness = 0.2 + 0.8 * fract(gate * 97.0);
    return exp(-d * d * SHARP) * brightness;
}

/// A soft-edged disc around @p axis, its limb from @p cosOuter to @p cosInner.
float skyDisc(vec3 dir, vec3 axis, float cosOuter, float cosInner) {
    // A limb of no width is a hard edge, for which smoothstep is undefined.
    float c = dot(dir, axis);
    return cosInner > cosOuter ? smoothstep(cosOuter, cosInner, c) : step(cosOuter, c);
}
