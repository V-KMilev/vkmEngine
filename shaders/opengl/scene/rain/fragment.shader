/** A streak of rain: soft across and toward its ends, covering what is behind it by its opacity, the reflection inputs too, and fogged at its own depth. */

#include "fog.glsl"

in vec2 vAt;
flat in vec3  vColor;
flat in float vAlpha;

layout(location = OUT_COLOR)          out vec4 FragColor;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV)    out vec4 ReflectEnv;

void main() {
    const float covers = vAlpha * (1.0 - vAt.x * vAt.x) * (1.0 - vAt.y * vAt.y * vAt.y * vAt.y);
    const vec4  fog    = fragmentFog();
    FragColor     = vec4((vColor * fog.a + fog.rgb) * covers, covers);
    ReflectWeight = vec4(0.0, 0.0, 0.0, covers);
    ReflectEnv    = vec4(0.0, 0.0, 0.0, covers);
}
