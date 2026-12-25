/** Water with waves, drawn on a level grid across its mesh's box (GLWater::drawGrid): a triangle strip a row of cells, made from gl_VertexID and gl_InstanceID. Both of water's vertex stages place it by waterPlace and waterClip, so that their depths agree (GLDepth::EYE_TEST_EQUAL). Needs instancing.glsl and viewmodel.glsl first. */

uniform int  u_gridObject;  ///< 1 + the object a grid draws; 0 draws the mesh's own vertices.
uniform vec4 u_gridArea;    ///< In mesh space: xy the least X and Z, zw the extent along them.
uniform vec3 u_gridCells;   ///< Cells along X and Z (xy), and the grid's height in mesh space (z).

bool onWaterGrid() { return u_gridObject != 0; }

uint waterObject() { return onWaterGrid() ? uint(u_gridObject - 1) : instanceObject(); }

/// The vertex's world position. On a grid, a corner of cell row gl_InstanceID, two vertices a column.
vec4 waterPlace() {
    if (!onWaterGrid()) return instanceWorldPosition();
    const vec2 at = vec2(float(gl_VertexID >> 1), float(gl_InstanceID + (gl_VertexID & 1)));
    const vec2 xz = u_gridArea.xy + at / u_gridCells.xy * u_gridArea.zw;
    return b_models[waterObject()] * vec4(xz.x, u_gridCells.z, xz.y, 1.0);
}

/// The clip position. A grid is never a viewmodel.
vec4 waterClip(vec4 worldPos) {
    return clipOnLayer(!onWaterGrid() && instanceIsViewmodel(), worldPos);
}
