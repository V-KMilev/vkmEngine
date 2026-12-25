/** The real SH L1 basis and its cosine-lobe convolution. The irradiance volume's bake (irradiance/relight) projects by them, and sampleIrradianceVolume evaluates E = A0*Y0*sh0 + A1*Y1*(n.y*sh1 + n.z*sh2 + n.x*sh3) by them. */

#include "constants.glsl"

const float SH_Y0 = 0.282095;  ///< Y(0, 0).
const float SH_Y1 = 0.488603;  ///< The scale of Y(1, -1), Y(1, 0) and Y(1, 1).

/// The cosine lobe's convolution, per band.
const float SH_A0 = PI;
const float SH_A1 = 2.0 * PI / 3.0;
/// Band 2's, and its zonal scale: Y(2, 0) = SH_Y20 * (3 z^2 - 1). No bake stores band 2: the lookup predicts it from L1 (ZH3).
const float SH_A2  = PI / 4.0;
const float SH_Y20 = 0.315392;
