/** An outline's rim: the mesh pushed out along its normal by u_width pixels of the window, at any distance. SKINNED poses position and normal by the bone palette first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"

uniform vec2  u_pixel;  ///< A pixel of the window in clip units at w = 1, across and up.
uniform float u_width;  ///< The push in pixels; 0 draws the mesh itself.

void main() {
    const vec4 world = instanceWorldPosition();
#ifdef SKINNED
    const vec3 normal = mat3(skinMatrix(instanceSkinBase())) * aNormal;
#else
    const vec3 normal = aNormal;
#endif
    vec4 clip = eyeClip(world);

    // The normal's direction on the screen, in pixels: one in clip units would stretch with the window's aspect.
    const vec4  along    = u_camera.viewProjection * vec4(normalMatrix(instanceModel()) * normal, 0.0);
    const vec2  inPixels = (along.xy * clip.w - clip.xy * along.w) / u_pixel;
    const float reach    = dot(inPixels, inPixels);
    const vec2  away     = reach > 0.0 ? inPixels * inversesqrt(reach) : vec2(0.0);
    clip.xy += away * u_width * u_pixel * clip.w;
    gl_Position = clip;
}
