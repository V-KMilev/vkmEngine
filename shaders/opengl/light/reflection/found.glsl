/** Whether this frame's reflection trace met anything (GLReflectionPass::trace). The color chain is filtered only on a frame that has a hit. */

layout(binding = 1, r32ui) uniform uimage2D u_found;

/// True when no ray met the scene this frame, so that a chain level has nothing to build.
bool chainUnread() {
    return imageLoad(u_found, ivec2(0)).r == 0u;
}
