/** The UI: solids and text in one program and draw call, alpha-blended over the scene. A solid rounds its corners and draws its border by a signed-distance box; text reads a distance atlas, 0.5 on the edge, and anti-aliases over one pixel. */
in vec2 vUV;
in vec4 vColor;
in vec4 vShape;  ///< xy the quad's size in pixels, z the corner radius, w the border width.
in vec4 vBorder;
flat in float vImage;

out vec4 FragColor;

layout(binding = UI_SLOT_ATLAS) uniform sampler2D u_tex;
layout(binding = UI_SLOT_IMAGE) uniform sampler2DArray u_image;  ///< The run's image's page; rows bottom-up.
uniform int u_imageLayer;
uniform int u_imageSrgb;  ///< 1: stored as sRGB, so sampling returns linear light.

#include "color.glsl"

void main() {
    // A solid's radius is never negative and the mark is: below half the mark is a glyph, whatever interpolation did.
    if (vShape.z < UI_TEXT_MARK * 0.5) {
        // One level finer than the footprint asks, so that the coarser level's averaging does not thin every stem.
        float dist  = texture(u_tex, vUV, -1.0).r;
        float perPx = length(vec2(dFdx(dist), dFdy(dist)));
        float cover = clamp((dist - 0.5) / max(perPx, 1e-5) + 0.5, 0.0, 1.0);
        FragColor = vec4(vColor.rgb, vColor.a * cover);
        return;
    }
    vec4 tint = vColor;
    if (vImage > 0.5) {
        vec4 texel = texture(u_image, vec3(vUV.x, 1.0 - vUV.y, float(u_imageLayer)));
        // The UI blends in display space; encode linear light back to it.
        if (u_imageSrgb != 0) texel.rgb = linearToSrgb(texel.rgb);
        tint *= texel;
    }
    if (vShape.z <= 0.0 && vShape.w <= 0.0) {
        FragColor = tint;
        return;
    }
    // Signed distance to the rounded box, in pixels, negative inside.
    vec2  halfSize = vShape.xy * 0.5;
    float radius   = min(vShape.z, min(halfSize.x, halfSize.y));
    vec2  p        = (vUV - 0.5) * vShape.xy;
    vec2  q        = abs(p) - halfSize + vec2(radius);
    float dist     = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float cover    = clamp(0.5 - dist, 0.0, 1.0);
    vec4  fill     = tint;
    if (vShape.w > 0.0) {
        float edge = clamp(0.5 + dist + vShape.w, 0.0, 1.0);
        fill = mix(fill, vBorder, edge);
    }
    FragColor = vec4(fill.rgb, fill.a * cover);
}
