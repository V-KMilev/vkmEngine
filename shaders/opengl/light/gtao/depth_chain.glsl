/** What GTAO's depth chain holds: linear view depth, a viewmodel's negative. The two layers are drawn through projections of their own, so each is occluded by itself alone, and to the other it is sky. */

#include "depth.glsl"

/// How many times its size a viewmodel is measured at, so that GTAO_RADIUS spans GTAO_VIEWMODEL_RADIUS of it: occlusion is the same at every scale.
const float VIEWMODEL_SCALE = GTAO_RADIUS / GTAO_VIEWMODEL_RADIUS;

/// Whether @p stored lies on a viewmodel.
bool isViewmodelDepth(float stored) { return stored < 0.0; }

/// The view depth that @p stored is to a pixel @p onViewmodel or not: SKY_DEPTH on the other layer.
float depthOnLayer(float stored, bool onViewmodel) {
    return isViewmodelDepth(stored) == onViewmodel ? abs(stored) : SKY_DEPTH;
}
