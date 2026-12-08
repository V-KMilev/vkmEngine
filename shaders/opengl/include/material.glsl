/** The per-draw material block, laid out as MaterialUBO (asset/gl_material.h), which notes each field. */

layout(std140, binding = UBO_MATERIAL) uniform MaterialBlock {
    vec4 albedo;
    vec4 emission;
    vec4 sheenColor;
    vec4 subsurfaceColor;
    vec4 attenuationColor;
    vec4 uvTransform;

    float metallic;
    float roughness;
    float ior;
    float ao;
    float normalScale;
    float clearcoat;
    float clearcoatRoughness;
    float subsurface;
    float transmission;
    float thicknessFactor;
    float alphaCutoff;
    int   type;
    int   textureFlags;
    float boxMapping;
    float _pad0;
    float _pad1;

    // A layered material's layers (MaterialAsset::layers).
    vec4 layerTint[MATERIAL_MAX_LAYERS];
    vec4 layerTiling[MATERIAL_MAX_LAYERS];
    vec4 layerSurface[MATERIAL_MAX_LAYERS];
    /// Each bound map's layer of its page: unit u in component u % 4 of vector u / 4.
    ivec4 mapLayers[MATERIAL_MAP_LAYER_VECS];
} u_material;

/// Where a mesh's @p uv reads the material's maps.
vec2 materialUV(vec2 uv) {
    return uv * u_material.uvTransform.xy + u_material.uvTransform.zw;
}

/// A box-mapped uv (MaterialAsset::boxMapping) of object-space @p pos, scaled to the drawn size, on the face that @p normal (object space) most nearly turns to as drawn. It counts along the object's axes from its own origin, or, where it @p stays in place, from the world's, so that pieces side by side carry one pattern on. @p tangent is that face's +u in object space, cross(normal, tangent) its +v.
vec2 boxUV(mat4 model, bool stays, vec3 pos, vec3 normal, out vec3 tangent) {
    const vec3 drawn = vec3(length(model[0].xyz), length(model[1].xyz), length(model[2].xyz));
    const vec3 from  = stays ? model[3].xyz * mat3(model) / max(drawn, vec3(1e-6)) : vec3(0.0);
    const vec3 p     = (pos * drawn + from) / u_material.boxMapping;
    const vec3 a = abs(normal / max(drawn, vec3(1e-6)));
    if (a.y >= a.x && a.y >= a.z) {
        tangent = vec3(1.0, 0.0, 0.0);
        return normal.y > 0.0 ? vec2(p.x, -p.z) : vec2(p.x, p.z);
    }
    if (a.x >= a.z) {
        tangent = vec3(0.0, 0.0, normal.x > 0.0 ? -1.0 : 1.0);
        return vec2(normal.x > 0.0 ? -p.z : p.z, p.y);
    }
    tangent = vec3(normal.z > 0.0 ? 1.0 : -1.0, 0.0, 0.0);
    return vec2(normal.z > 0.0 ? p.x : -p.x, p.y);
}

/// Where the map on unit @p slot is read at @p uv: in its layer of the page bound there.
vec3 mapAt(int slot, vec2 uv) {
    return vec3(uv, float(u_material.mapLayers[slot / 4][slot % 4]));
}

/// Whether the material binds a map on unit @p slot (a MATERIAL_SLOT_*).
bool hasTex(int slot) {
    return (u_material.textureFlags & (1 << slot)) != 0;
}
