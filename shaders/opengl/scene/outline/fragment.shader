/** An outline's rim in one color: no light reaches it and nothing is reflected onto it. */
flat in vec4 vColor;  ///< Its color over the exposure, and the alpha a step of the pass writes.

layout(location = OUT_COLOR) out vec4 FragColor;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV) out vec4 ReflectEnv;

void main() {
    FragColor     = vColor;
    ReflectWeight = vec4(0.0);
    ReflectEnv    = vec4(0.0);
}
