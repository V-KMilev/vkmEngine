/** The surfaces of deep snow that are drawn in this frame, each as an instance of one of two draws (GLSnow): a cell drawn whole, or cut finely. */

/// An entry of a glMultiDrawElementsIndirect.
struct SnowDraw {
    uint count;
    uint instanceCount;
    uint firstIndex;
    int  baseVertex;
    uint baseInstance;
};

layout(std430, binding = SSBO_SNOW_DRAWN) SNOW_DRAWN_ACCESS buffer SnowDrawn {
    SnowDraw b_snowDraws[2];                ///< Of those drawn whole, and of those cut finely.
    uint     b_snowSurfaces[SNOW_SURFACES]; ///< Those drawn whole from the first on, those cut finely from the last on.
};

/// Where the surface that is @p instance of its draw is listed.
int snowSurfaceAt(int instance, bool fine) {
    return fine ? SNOW_SURFACES - 1 - instance : instance;
}

/// A surface as it is listed: the knots it @p hangs on, two bits a corner, its cell, and on which of SNOW_WAYS something @p trod at the edge of that, a bit a way.
uint snowListed(uint hangs, int ring, ivec2 cell, uint trod) {
    return hangs | uint(cell.x) << 8 | uint(cell.y) << 15 | uint(ring) << 22 | trod << 24;
}

uint  snowHangsOf(uint listed) { return listed & 255u; }
ivec2 snowCellOf(uint listed)  { return ivec2(listed >> 8 & 127u, listed >> 15 & 127u); }
int   snowRingOf(uint listed)  { return int(listed >> 22 & 3u); }
uint  snowTrodOf(uint listed)  { return listed >> 24 & 15u; }
