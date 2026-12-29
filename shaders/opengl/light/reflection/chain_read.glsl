/** The lit scene, blurred as a hit asks. Needs u_sceneColor and u_chain declared. */

/// The lit scene at @p lod levels blurred: level 0 is the scene, the chain holds those below.
vec3 chainAt(vec2 uv, float lod) {
    if (lod >= 1.0) return textureLod(u_chain, uv, lod - 1.0).rgb;
    const vec3 sharp = textureLod(u_sceneColor, uv, 0.0).rgb;
    return lod <= 0.0 ? sharp : mix(sharp, textureLod(u_chain, uv, 0.0).rgb, lod);
}
