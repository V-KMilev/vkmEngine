/** The [-0.5, 0.5] cube made from gl_VertexID: 36 vertices drawn with no vertex buffer (GLUnitCube), counter-clockwise seen from outside. */

/// Corner i is +0.5 along x, y and z where bits 0, 1 and 2 of i are set.
const int UNIT_CUBE_CORNERS[36] = int[36](
    0, 3, 1,  0, 2, 3,  // -Z
    5, 6, 4,  5, 7, 6,  // +Z
    4, 2, 0,  4, 6, 2,  // -X
    1, 7, 5,  1, 3, 7,  // +X
    2, 7, 3,  2, 6, 7,  // +Y
    4, 1, 5,  4, 0, 1   // -Y
);

vec3 unitCubeCorner() {
    const int corner = UNIT_CUBE_CORNERS[gl_VertexID];
    return vec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1) - 0.5;
}
