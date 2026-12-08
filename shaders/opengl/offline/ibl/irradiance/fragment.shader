/** IBL bake: cosine-weighted diffuse irradiance over PI, which a reader multiplies by the albedo alone. Directions are drawn by the cosine, and each reads the level whose texel covers its share of the hemisphere (Colbert and Krivanek, GPU Gems 3 ch. 20), so that a small sun is averaged in rather than hit or missed. */
in vec3 vLocalPos;

out vec4 FragColor;

layout(binding = BAKE_SLOT_SOURCE) uniform samplerCube u_envCube;

#include "constants.glsl"
#include "../sampling.glsl"

const uint SAMPLE_COUNT = 1024u;

void main() {
    vec3 N = normalize(vLocalPos);

    vec3 right, up;
    basisAcross(N, right, up);

    const float envRes = float(textureSize(u_envCube, 0).x);

    vec3 irradiance = vec3(0.0);
    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        vec2  xi       = hammersley(i, SAMPLE_COUNT);
        float phi      = 2.0 * PI * xi.x;
        float cosTheta = sqrt(1.0 - xi.y);
        float sinTheta = sqrt(xi.y);
        vec3  L = (cos(phi) * sinTheta) * right + (sin(phi) * sinTheta) * up + cosTheta * N;

        float pdf      = max(cosTheta, 1e-4) / PI;
        float saSample = 1.0 / (float(SAMPLE_COUNT) * pdf);
        irradiance += textureLod(u_envCube, L, cubeMipForSolidAngle(saSample, envRes)).rgb;
    }

    // The integral of L cos over the hemisphere is PI times the samples' mean, so over PI it is the mean.
    FragColor = vec4(irradiance / float(SAMPLE_COUNT), 1.0);
}
