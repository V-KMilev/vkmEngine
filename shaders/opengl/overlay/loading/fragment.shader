/** The loading screen's backdrop (GLLoadingPass): its shade, a glow and a picture, the engine's mark or a game's own. Its steps and words are a draw list drawn over it. */

#include "color.glsl"

in vec2 vUV;

out vec4 FragColor;

layout(binding = LOADING_SLOT_PICTURE) uniform sampler2DArray u_picture;
uniform vec2  u_size;          ///< The viewport, in pixels.
uniform vec3  u_shade;         ///< As the display shows it, as are the glow and the tint.
uniform vec4  u_glow;          ///< Alpha at its middle.
uniform vec4  u_glowPlace;     ///< Its middle (xy) and its reach across and down (zw), in pixels from the viewport's top left.
uniform int   u_hasPicture;
uniform float u_pictureLayer;  ///< Its layer of the page bound.
uniform vec4  u_pictureUV;     ///< What takes vUV to the picture's uv: xy a scale, zw an offset. Outside 0..1 it shows none.
uniform vec4  u_tint;          ///< Multiplies the picture.
uniform float u_opacity;

void main() {
    vec3 color = u_shade;

    // The glow falls off as (1 - t^2)^2 from its middle to its reach, so no edge shows.
    const vec2  px    = vec2(vUV.x, 1.0 - vUV.y) * u_size;
    const vec2  off   = (px - u_glowPlace.xy) / max(u_glowPlace.zw, vec2(1.0));
    const float fall  = max(1.0 - dot(off, off), 0.0);
    color = mix(color, u_glow.rgb, u_glow.a * fall * fall);

    // Without a picture the unit is not sampled, as it holds something else. No flip: the loader asks for bottom-up rows, the way v runs.
    if (u_hasPicture != 0) {
        const vec2 uv     = vUV * u_pictureUV.xy + u_pictureUV.zw;
        const vec4 texel  = texture(u_picture, vec3(clamp(uv, 0.0, 1.0), u_pictureLayer));
        const bool inside = all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)));
        if (inside) color = mix(color, linearToSrgb(texel.rgb) * u_tint.rgb, texel.a * u_tint.a);
    }

    FragColor = vec4(color, u_opacity);
}
