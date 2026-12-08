/** Spreads a lightmap page's texels one texel past the charts, in place (GLLightmapBaker): an uncovered texel takes its nearest covered neighbor's place, a side before a corner, so that filtering across a chart's edge finds a texel baked for nearly the place it shows. The nearest, not a mean, as a mean of two charts' places can lie inside the mesh. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, rgba32f) uniform image2D u_position;  ///< w: 0 where nothing covers it, 1 where a receiver does, plus one for each pass up to the one that covered it.
layout(binding = 1, rgba16f) uniform image2D u_normal;

uniform ivec2 u_held;    ///< The texels of the scratch that its receivers take, from its first.
uniform ivec2 u_origin;  ///< The first texel of the rows this dispatch spreads.
uniform int   u_pass;    ///< From 1.

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy) + u_origin;
    if (any(greaterThanEqual(texel, u_held)) || imageLoad(u_position, texel).w > 0.0) return;

    // The sides, then the corners, each in a fixed order, so that a bake is the same every time.
    const ivec2 around[8] = ivec2[8](
        ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1),
        ivec2(1, 1), ivec2(-1, 1), ivec2(1, -1), ivec2(-1, -1)
    );
    for (int i = 0; i < 8; ++i) {
        const ivec2 at    = clamp(texel + around[i], ivec2(0), u_held - 1);
        const vec4  place = imageLoad(u_position, at);
        // One this pass covers is uncovered still, whether its write is seen yet or not.
        if (place.w == 0.0 || place.w > float(u_pass)) continue;
        imageStore(u_position, texel, vec4(place.xyz, float(u_pass + 1)));
        imageStore(u_normal, texel, imageLoad(u_normal, at));
        return;
    }
}
