/** The cells between the knots of deep snow (GLSnow), in blocks that are seen or left out as one. */

struct SnowBlock {
    float low;   ///< How deep and how high its surfaces reach, in meters.
    float high;
    uint  cells[SNOW_BLOCK * SNOW_BLOCK];  ///< The knots that each cell's surfaces hang on, two bits a corner and 0 for none; then, a bit each, whether that is cut finely (snowFineAt).
};

/// The bit of a cell that says whether its surface @p layer is cut finely wherever it is drawn.
int snowFineAt(int layer) {
    return 8 * SNOW_LAYERS + layer;
}

layout(std430, binding = SSBO_SNOW_BLOCKS) SNOW_BLOCKS_ACCESS buffer SnowBlocks { SnowBlock b_snowBlocks[]; };

int snowBlockIndex(int ring, ivec2 block) {
    const int side = SNOW_CELLS / SNOW_BLOCK;
    return (ring * side + block.y) * side + block.x;
}
