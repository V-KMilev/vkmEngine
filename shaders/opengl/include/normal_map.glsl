/** How a normal map bends what it lies on: a mesh, a layer of the ground, a decal and smoke alike. */

/// The normal, in the tangent frame, that texel @p stored gives at a material's @p scale (MaterialAsset::normalScale). A map holds x and y alone (BC5 or RG8), and as in glTF the scale leans what the map holds. Not of unit length.
vec3 mapNormal(vec2 stored, float scale) {
    const vec2 lean = stored * 2.0 - 1.0;
    // A little of z is always left, so that a scale of 0 gives straight up.
    return vec3(lean * scale, sqrt(max(1.0 - dot(lean, lean), 1e-6)));
}
