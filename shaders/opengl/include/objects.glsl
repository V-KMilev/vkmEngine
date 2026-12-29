/** Every object's model matrix, look and world box, by object index (GLObjectBuffer). */

/// Floats, not a vec3, whose alignment would leave a gap in std430.
struct InstanceLook {
    uint  flags;
    float red;
    float green;
    float blue;
};

layout(std430, binding = SSBO_INSTANCE_MODELS) readonly buffer InstanceModels { mat4 b_models[]; };
layout(std430, binding = SSBO_INSTANCE_LOOKS) readonly buffer InstanceLooks { InstanceLook b_looks[]; };
/// Six floats an object: its least corner, then its greatest.
layout(std430, binding = SSBO_INSTANCE_BOXES) readonly buffer InstanceBoxes { float b_boxes[]; };

void objectBox(uint object, out vec3 lo, out vec3 hi) {
    const uint at = object * 6u;
    lo = vec3(b_boxes[at], b_boxes[at + 1u], b_boxes[at + 2u]);
    hi = vec3(b_boxes[at + 3u], b_boxes[at + 4u], b_boxes[at + 5u]);
}

/// What @p object's material's albedo is multiplied by (Mesh::color).
vec3 objectColor(uint object) {
    return vec3(b_looks[object].red, b_looks[object].green, b_looks[object].blue);
}

/// The place of @p object's Water in b_waterBodies. Only for the object of a water run.
uint objectWaterBody(uint object) {
    return (b_looks[object].flags >> INSTANCE_WATER_SHIFT) - 1u;
}

bool objectIsViewmodel(uint object) {
    return (b_looks[object].flags & INSTANCE_FLAG_VIEWMODEL) != 0u;
}

/// How far the wind bends @p object (MaterialAsset::sway).
float objectSway(uint object) {
    return float((b_looks[object].flags >> INSTANCE_SWAY_SHIFT) & INSTANCE_SWAY_MASK) / INSTANCE_SWAY_ONE;
}

/// Whether @p object never moves (ObjectDraw::fixed).
bool objectStays(uint object) {
    return (b_looks[object].flags & INSTANCE_FLAG_FIXED) != 0u;
}

/// Whether puddles stand on @p object (RenderObjects::isGround).
bool objectHoldsWater(uint object) {
    return (b_looks[object].flags & INSTANCE_FLAG_GROUND) != 0u;
}

/// Which decals land on @p object: DECAL_LANDS_SCENERY where it never moves, else DECAL_LANDS_MOVABLE, and none on a viewmodel, which lies where its own projection draws it.
uint objectLandsOn(uint object) {
    if (objectIsViewmodel(object)) return 0u;
    return objectStays(object) ? DECAL_LANDS_SCENERY : DECAL_LANDS_MOVABLE;
}
