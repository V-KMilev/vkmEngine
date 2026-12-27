/** A billboard particle without attributes: the corner from gl_VertexID, the particle by gl_InstanceID past the run's first, the quad on the camera's axes turned by its angle, or a streak from the particle to its trail's end, turned to face the eye. An alpha one is lit as a ball by the light at its center, which every corner takes, as a corner may lie past a wall the puff is not. */
struct Particle {
    vec4 positionSize;  ///< xyz the world position, w half the billboard's width.
    vec4 color;
    vec4 params;        ///< x edge softness (0 hard to 1 soft), y angle, z its texture (0 none), w 1 on the viewmodel layer.
    vec4 uvRect;        ///< Its sheet frame: xy the corner at (-1,-1), zw the size.
    vec4 trail;         ///< xyz where it streaks to behind it, in world space; w emission or bend.
    vec4 uvNext;        ///< xy the next sheet frame's corner, z how far it faded into it, w its normal map (0 none).
};

layout(std430, binding = SSBO_PARTICLES) readonly buffer ParticleBlock {
    Particle particles[];
} u_particles;

#include "camera.glsl"
#include "constants.glsl"
#include "cluster_grid.glsl"
#include "shadows.glsl"
#include "ambient.glsl"
#include "light.glsl"

uniform int u_firstInstance;  ///< The run's first particle, as gl_InstanceID starts at 0 every draw.
uniform int u_blend;          ///< PARTICLE_*: only an alpha one is lit.

out vec2  vCorner;
flat out vec2 vAxisX;  ///< The card's own x, then y, in the view's right and up: turned or streaked.
flat out vec2 vAxisY;
out vec2  vUV;
out vec2  vUVNext;     ///< The same corner of the next frame.
flat out vec4 vFrame;  ///< The sheet frame's rect, which the fragment keeps its reads inside.
flat out vec3 vNext;   ///< xy the next frame's corner, z the fade.
out vec4  vColor;
out float vSoftness;
out float vSize;       ///< Half the billboard's width, how deep its fade runs.
flat out int vViewmodel;  ///< Drawn as a viewmodel mesh: its depth is the squashed band, so no fade.
flat out float vExtra;    ///< The share of its color it gives off, or how far it bends the view.
flat out vec3 vAmbient;   ///< The light at its center, for an alpha one.
flat out vec3 vLightColor;
flat out vec3 vLightDir;
out float vCovered;

void main() {
    Particle p = u_particles.particles[u_firstInstance + gl_InstanceID];

    // Triangle-strip corners: (-1,-1), (1,-1), (-1,1), (1,1).
    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    vCorner   = corner;
    vUV       = p.uvRect.xy + (corner * 0.5 + 0.5) * p.uvRect.zw;
    vUVNext   = p.uvNext.xy + (corner * 0.5 + 0.5) * p.uvRect.zw;
    vNext     = p.uvNext.xyz;
    vFrame    = p.uvRect;
    vColor    = p.color;
    vSoftness = p.params.x;
    vSize     = p.positionSize.w;
    vExtra    = p.trail.w;

    vec3 camRight = cameraRight();
    vec3 camUp    = cameraUp();
    float size = p.positionSize.w;

    vec3 center = p.positionSize.xyz + p.trail.xyz * 0.5;
    vec3 toEye  = toViewer(center);
    // The trail as the eye sees it, which has no length where it runs straight at the eye.
    vec3  seen = p.trail.xyz - toEye * dot(p.trail.xyz, toEye);
    float span = length(seen);
    vec3  world;
    if (span > 1e-4) {
        // From the particle to its trail's end, capped by half its width at either; corner.y = 1, the top of its frame, leads.
        vec3 along  = seen / span;
        vec3 across = cross(toEye, along);
        world  = p.positionSize.xyz + p.trail.xyz * (0.5 - 0.5 * corner.y) + across * (corner.x * size) - along * (corner.y * size);
        vAxisX = vec2(dot(across, camRight), dot(across, camUp));
        vAxisY = -vec2(dot(along, camRight), dot(along, camUp));
    } else {
        float c = cos(p.params.y);
        float s = sin(p.params.y);
        vAxisX = vec2(c, s);
        vAxisY = vec2(-s, c);
        vec2 turned = vAxisX * corner.x + vAxisY * corner.y;
        world = p.positionSize.xyz + (camRight * turned.x + camUp * turned.y) * size;
    }
    vViewmodel  = p.params.w > 0.5 ? 1 : 0;
    gl_Position = clipOnLayer(vViewmodel == 1, vec4(world, 1.0));
    vCovered    = coveredWay(center, toEye, toEye);

    vAmbient    = vec3(1.0);
    vLightColor = vec3(0.0);
    vLightDir   = vec3(0.0, 1.0, 0.0);
    if (u_blend == PARTICLE_ALPHA) {
        ParticleLight lit = particleLightAt(center, size);
        vAmbient    = lit.ambient;
        vLightColor = lit.color;
        vLightDir   = lit.direction;
    }
}
