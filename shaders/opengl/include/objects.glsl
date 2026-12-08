/** Every object's model matrix, flags and world box, by object index (GLObjectBuffer). */

layout(std430, binding = SSBO_INSTANCE_MODELS) readonly buffer InstanceModels { mat4 b_models[]; };
layout(std430, binding = SSBO_INSTANCE_FLAGS) readonly buffer InstanceFlags { uint b_flags[]; };
/// Six floats an object: its least corner, then its greatest.
layout(std430, binding = SSBO_INSTANCE_BOXES) readonly buffer InstanceBoxes { float b_boxes[]; };

void objectBox(uint object, out vec3 lo, out vec3 hi) {
    const uint at = object * 6u;
    lo = vec3(b_boxes[at], b_boxes[at + 1u], b_boxes[at + 2u]);
    hi = vec3(b_boxes[at + 3u], b_boxes[at + 4u], b_boxes[at + 5u]);
}

/// The place of @p object's Water in b_waterBodies. Only for the object of a water run.
uint objectWaterBody(uint object) {
    return (b_flags[object] >> INSTANCE_WATER_SHIFT) - 1u;
}

bool objectIsViewmodel(uint object) {
    return (b_flags[object] & INSTANCE_FLAG_VIEWMODEL) != 0u;
}

/// Whether @p object never moves (ObjectDraw::fixed).
bool objectStays(uint object) {
    return (b_flags[object] & INSTANCE_FLAG_FIXED) != 0u;
}

/// Which decals land on @p object: DECAL_LANDS_SCENERY where it never moves, else DECAL_LANDS_MOVABLE, and none on a viewmodel, which lies where its own projection draws it.
uint objectLandsOn(uint object) {
    if (objectIsViewmodel(object)) return 0u;
    return objectStays(object) ? DECAL_LANDS_SCENERY : DECAL_LANDS_MOVABLE;
}
