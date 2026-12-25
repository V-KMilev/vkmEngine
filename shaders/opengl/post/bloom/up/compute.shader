/** Bloom's upsample: the smaller level, tent-filtered, added into the next larger one, a level per dispatch. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = BLOOM_SLOT_SOURCE) uniform sampler2D u_src;
layout(binding = 0, rgba16f) uniform image2D u_dst;

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size  = imageSize(u_dst);
    if (any(greaterThanEqual(texel, size))) return;

    // The taps lie a texel of the smaller level apart. Closer together, the glow would crawl as its light moves. Farther apart, they would draw a small light again beside itself.
    const vec2 uv = (vec2(texel) + 0.5) / vec2(size);

    vec3 a = textureLodOffset(u_src, uv, 0.0, ivec2(-1,  1)).rgb;
    vec3 b = textureLodOffset(u_src, uv, 0.0, ivec2( 0,  1)).rgb;
    vec3 c = textureLodOffset(u_src, uv, 0.0, ivec2( 1,  1)).rgb;

    vec3 d = textureLodOffset(u_src, uv, 0.0, ivec2(-1,  0)).rgb;
    vec3 e = textureLod(u_src, uv, 0.0).rgb;
    vec3 f = textureLodOffset(u_src, uv, 0.0, ivec2( 1,  0)).rgb;

    vec3 g = textureLodOffset(u_src, uv, 0.0, ivec2(-1, -1)).rgb;
    vec3 h = textureLodOffset(u_src, uv, 0.0, ivec2( 0, -1)).rgb;
    vec3 i = textureLodOffset(u_src, uv, 0.0, ivec2( 1, -1)).rgb;

    vec3 result = e * 4.0;
    result += (b + d + f + h) * 2.0;
    result += (a + c + g + i);
    result *= (1.0 / 16.0);

    imageStore(u_dst, texel, imageLoad(u_dst, texel) + vec4(result, 0.0));
}
