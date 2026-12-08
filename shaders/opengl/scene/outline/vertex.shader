/** An outline's rim: the mesh pushed out along its normal by its width in pixels of the window, at any distance. The instance names the rim's record (GLOutlinePass::Record). SKINNED poses position and normal by the bone palette first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#define INSTANCE_RIMS
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"

struct OutlineRim {
    vec4  color;   ///< Its color in rgb.
    uint  object;
    float width;   ///< Its push in pixels.
    uint  pad0;
    uint  pad1;
};

layout(std430, binding = SSBO_OUTLINE_RIMS) readonly buffer OutlineRims { OutlineRim b_rims[]; };

uint rimObject(uint rim) { return b_rims[rim].object; }

uniform vec2  u_pixel;  ///< A pixel of the window in clip units at w = 1, across and up.
uniform float u_widen;  ///< 1 pushes each rim out by its width; 0 draws the mesh itself.
uniform vec4  u_tint;   ///< What a rim's color is times, over the exposure, and in w the alpha a step of the pass writes.

flat out vec4 vColor;

void main() {
    const OutlineRim rim   = b_rims[aInstance];
    const vec4       world = instanceWorldPosition();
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
    clip.xy += away * rim.width * u_widen * u_pixel * clip.w;
    gl_Position = clip;
    vColor      = vec4(rim.color.rgb * u_tint.rgb, u_tint.a);
}
