/** The light buffer and the falloff of lights. Light is GpuLight (frame/light/gl_lights.h). */

#include "clouds.glsl"

struct Light {
    vec4 position;
    vec4 color;
    vec4 direction;
    vec4 spot;
    vec4 bake;
};

layout(std430, binding = SSBO_LIGHTS) readonly buffer LightsBlock {
    int   lightCount;
    int   _lp0; int _lp1; int _lp2;
    Light lights[MAX_LIGHTS];
} u_lights;

/// The smooth window that takes a light to exactly zero at its radius.
float distanceWindow(float dist, float radius) {
    float window = clamp(1.0 - pow(dist / max(radius, 1e-3), 4.0), 0.0, 1.0);
    return window * window;
}

/// Inverse-square falloff, windowed to zero at @p radius, on a ball of radius @p size: at most 3 / size^2, its mean over a ball the light is in.
float distanceAttenuation(float dist, float radius, float size) {
    return distanceWindow(dist, radius) / max(dist * dist, max(size * size / 3.0, 1e-4));
}

/// The type a light's shadow is read as: a spot that casts through a cube is read as a point light.
int shadowTypeOf(Light light) {
    int type = int(light.position.w);
    return type == LIGHT_SPOT && light.bake.y > 0.5 ? LIGHT_POINT : type;
}

/// 1 inside the inner angle, 0 past the outer, squared between. spot.xy are 1 / (cos inner - cos outer) and -cos outer times that.
float spotAttenuation(Light light, vec3 L) {
    float cone = clamp(dot(light.direction.xyz, -L) * light.spot.x + light.spot.y, 0.0, 1.0);
    return cone * cone;
}

/// The falloff at @p p on something of radius @p size, 0 for a surface, and the unit @p L toward the light. A directional one falls off under a closed cover of clouds alone, to nothing; the shade of broken ones goes with its shadow.
float punctualAttenuation(Light light, int type, vec3 p, float size, out vec3 L) {
    if (type == LIGHT_DIRECTIONAL) {
        L = -light.direction.xyz;
        return coverClosed() ? 0.0 : 1.0;
    }
    vec3  toLight = light.position.xyz - p;
    float dist    = length(toLight);
    L = toLight / max(dist, 1e-4);
    float atten = distanceAttenuation(dist, light.direction.w, size);
    if (type == LIGHT_SPOT) atten *= spotAttenuation(light, L);
    return atten;
}
