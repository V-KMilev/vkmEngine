/** A billboard particle: a soft round sprite or a frame of the emitter's texture, tinted by its color. An additive one gives off its color, an alpha one gives off its emission's share of its color and is lit as a ball for the rest, and a distortion one bends the scene behind it. */

#include "camera.glsl"
#include "normal_map.glsl"
#include "shade.glsl"

layout(binding = PARTICLE_SLOT_NORMAL) uniform sampler2DArray u_normalMap;  ///< Read while u_normalMapped.
uniform int u_normalMapLayer;

uniform int u_normalMapped;  ///< 1 while an alpha run lights its puffs by a normal map.

in vec2  vCorner;
flat in vec2 vAxisX;
flat in vec2 vAxisY;
in vec2  vUV;
in vec2  vUVNext;
flat in vec4 vFrame;
flat in vec3 vNext;
in vec4  vColor;
in float vSoftness;
in float vSize;
flat in int vViewmodel;
flat in float vExtra;
flat in vec3 vAmbient;
flat in vec3 vLightColor;
flat in vec3 vLightDir;

/// @p sheet, layer @p layer, at @p uv, held half a coarser texel inside the frame at @p corner, so that a filtered read takes nothing of the frame beside it.
vec4 frameRead(sampler2DArray sheet, int layer, vec2 uv, vec2 corner) {
    vec2 inset = 0.5 * exp2(ceil(textureQueryLod(sheet, uv).x)) / vec2(textureSize(sheet, 0).xy);
    inset = min(inset, vFrame.zw * 0.5);
    return texture(sheet, vec3(clamp(uv, corner + inset, corner + vFrame.zw - inset), float(layer)));
}

/// @p sheet, layer @p layer, where the particle is in it: this frame, faded into the next as far as it has gone.
vec4 sheetRead(sampler2DArray sheet, int layer) {
    vec4 here = frameRead(sheet, layer, vUV, vFrame.xy);
    return vNext.z > 0.0 ? mix(here, frameRead(sheet, layer, vUVNext, vNext.xy), vNext.z) : here;
}

void main() {
    if (!shownHere()) discard;
    vec4  color   = vColor;
    vec4  sprite  = vec4(1.0);
    float falloff = 1.0;
    float r       = length(vCorner);
    if (u_textured == 1) {
        sprite = sheetRead(u_sprite, u_spriteLayer);
    } else {
        if (r > 1.0) discard;
        falloff = edgeFalloff(vSoftness, r);
    }
    falloff *= softFade(vSize * vSoftness, vViewmodel == 1);

    // Where on the card this is, and the card's axes, in the view's right and up.
    mat2 card   = mat2(vAxisX, vAxisY);
    vec2 facing = card * vCorner;

    if (u_blend == PARTICLE_DISTORTION) {
        // A texture is a normal map; the disc bulges out from its middle, most halfway out.
        vec2 lean = bendOf(sprite);
        vec2 bend = u_textured == 1 ? card * lean : facing * (1.0 - r) * 2.0;
        writeBent(lean, heldBend(bend) * vExtra * falloff * color.a, falloff * color.a);
        return;
    }

    color *= u_textured == 1 ? sprite : vec4(1.0);
    vec3 rgb = color.rgb;
    if (u_blend == PARTICLE_ALPHA) {
        // A sphere's normal under the card, in the world: across the view as the card lies, and toward the eye.
        vec3  camRight = cameraRight();
        vec3  camUp    = cameraUp();
        vec3  camBack  = cameraBack();
        float reach    = length(facing);
        vec2  c        = reach > 1e-6 ? facing / reach * min(r, 1.0) : vec2(0.0);
        float toEye    = sqrt(max(1.0 - dot(c, c), 0.0));
        // A normal map's folds in place of the ball, turned with the card.
        if (u_normalMapped == 1) {
            vec3 folds = mapNormal(sheetRead(u_normalMap, u_normalMapLayer).rg, 1.0);
            c     = card * folds.xy;
            toEye = folds.z;
        }
        vec3  n        = normalize(camRight * c.x + camUp * c.y + camBack * toEye);
        float wrap     = 0.5 + 0.5 * dot(n, vLightDir);
        rgb = color.rgb * mix(vAmbient + vLightColor * wrap, vec3(1.0), vExtra);
    }
    writeParticle(rgb, color.a * falloff);
}
