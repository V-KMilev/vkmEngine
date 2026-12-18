/** Color resolve: the multisample lit color and reflection inputs to one value a pixel, each sample weighted by 1 / (1 + brightest channel) after the exposure (Karis), so that one bright sample cannot leave an edge unantialiased. Depth and the sky shut out take sample 0, as resolve/geometry does. */

layout(binding = POST_SLOT_SCENE_COLOR) uniform sampler2DMS u_color;
layout(binding = POST_SLOT_SCENE_DEPTH) uniform sampler2DMS u_depth;
layout(binding = REFLECT_SLOT_WEIGHT)   uniform sampler2DMS u_weight;
layout(binding = REFLECT_SLOT_ENV)      uniform sampler2DMS u_env;
layout(binding = POST_SLOT_SKY_SHUT)   uniform sampler2DMS u_skyShut;

uniform int   u_samples;
uniform float u_exposure;       ///< 2^EV the composite scales the frame by.
uniform int   u_reflectInputs;  ///< 1 while a reflection reads them this frame.

layout(location = OUT_COLOR)          out vec4 Color;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV)    out vec4 ReflectEnv;
layout(location = OUT_SKY_SHUT)       out vec4 SkyShut;

/// A sample's weight in its pixel, the color's and the reflection inputs' alike: any other average leaves the reflection resolve a fringe along a silhouette.
float sampleWeight(vec4 c) {
    return 1.0 / (1.0 + u_exposure * max(max(c.r, c.g), max(c.b, 0.0)));
}

void main() {
    const ivec2 texel = ivec2(gl_FragCoord.xy);

    // A pixel one surface covers whole holds one value in every sample of every output: that value, its reflection inputs read once.
    const vec4 first = texelFetch(u_color, texel, 0);
    vec3  color = vec3(0.0);
    float alpha = 0.0;
    float total = 0.0;
    bool  whole = true;
    for (int i = 0; i < u_samples; ++i) {
        const vec4  c = i == 0 ? first : texelFetch(u_color, texel, i);
        const float w = sampleWeight(c);
        color += c.rgb * w;
        total += w;
        alpha += c.a;
        whole  = whole && c == first;
    }
    gl_FragDepth = texelFetch(u_depth, texel, 0).r;
    SkyShut      = texelFetch(u_skyShut, texel, 0);

    if (whole) {
        Color         = first;
        ReflectWeight = u_reflectInputs == 1 ? texelFetch(u_weight, texel, 0) : vec4(0.0);
        ReflectEnv    = u_reflectInputs == 1 ? vec4(texelFetch(u_env, texel, 0).rgb, 1.0) : vec4(0.0);
        return;
    }

    vec4 weight = vec4(0.0);
    vec3 env    = vec3(0.0);
    if (u_reflectInputs == 1) {
        for (int i = 0; i < u_samples; ++i) {
            const vec4  c = texelFetch(u_color, texel, i);
            const float w = sampleWeight(c);
            weight += texelFetch(u_weight, texel, i) * w;
            env    += texelFetch(u_env, texel, i).rgb * w;
        }
    }
    Color         = vec4(color / total, alpha / float(u_samples));
    ReflectWeight = weight / total;
    ReflectEnv    = vec4(env / total, 1.0);
}
