/** A texture's picture for the editor (TexturePictureRequest): a part of the image and the channels asked for, over a checker that alpha shows. Colors are display values: a color image is encoded for display again, a normal map gets the blue that it does not hold, data is shown as stored. */
in vec2 vUV;

out vec4 FragColor;

layout(binding = PREVIEW_SLOT_SOURCE) uniform sampler2DArray u_image;
uniform int u_imageLayer;  ///< The image's layer in its page.

uniform vec4 u_rect;      ///< The image's UV at the picture's lower left (xy) and upper right (zw).
uniform vec4 u_channels;  ///< 1 for each channel shown, in RGBA order.
uniform int  u_encode;    ///< 1: u_image samples to linear values.
uniform int  u_normal;    ///< 1: u_image holds the x and y of a normal alone.
uniform vec2 u_checks;    ///< Checker squares across and down the image.
uniform vec3 u_checkDark;
uniform vec3 u_checkLight;
uniform vec4 u_around;    ///< The color beyond the image, alpha included.

#include "color.glsl"  // linearToSrgb

void main() {
    vec2 at = mix(u_rect.xy, u_rect.zw, vUV);
    if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) {
        FragColor = u_around;
        return;
    }
    vec2 square = floor(at * u_checks);
    vec3 check  = mod(square.x + square.y, 2.0) < 1.0 ? u_checkDark : u_checkLight;
    vec4 texel  = texture(u_image, vec3(at, float(u_imageLayer)));
    vec2 bend   = texel.rg * 2.0 - 1.0;
    if (u_normal == 1) texel.b = 0.5 + 0.5 * sqrt(max(0.0, 1.0 - dot(bend, bend)));
    vec3 shown  = (u_encode == 1 ? linearToSrgb(texel.rgb) : texel.rgb) * u_channels.rgb;
    float alpha = u_channels.a > 0.0 ? texel.a : 1.0;
    FragColor   = vec4(mix(check, shown, alpha), 1.0);
}
