/** Takes a level of the sky's baked light that is shown toward the same level of the next bake's (GLIBL::fade). */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, rgba16f) uniform imageCube u_shown;
layout(binding = 1, rgba16f) uniform readonly imageCube u_next;

uniform float u_share;  ///< How much of the way.

void main() {
    ivec3 texel = ivec3(gl_GlobalInvocationID);  // z is the face.
    imageStore(u_shown, texel, mix(imageLoad(u_shown, texel), imageLoad(u_next, texel), u_share));
}
