#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>


namespace Vkm::Engine {

/**
 * @brief Every binding point and texture unit the backend and its GLSL shaders share, once.
 *
 * Columns: namespace, name, value, the #define shaderConstants gives every stage, a note. Material maps take the lowest units, then shadows, IBL and post. A fragment output is the scene target's color attachment of that number.
 *
 * A new texture unit shares one that no pass reading it binds, or the numbering grows past the per-stage count. GPU tests check that no program reads two samplers through one unit (tests/render/opengl/shaders.cpp). Image units and the outputs of a pass's own target are numbered where they are bound. A note is bare macro tokens, so it holds no apostrophe.
 */
#define VKM_GL_BINDINGS(X)                                                                                                                                                \
    X(UBOBindingPoints,       MATERIAL,              0,  UBO_MATERIAL,                        Per-material PBR properties)                                                \
    X(UBOBindingPoints,       WEATHER,               1,  UBO_WEATHER,                         The scene weather (WeatherBlock))                                           \
    X(UBOBindingPoints,       CAMERA,                2,  UBO_CAMERA,                          CameraBlock: matrices + position + viewport + planes)                       \
    X(UBOBindingPoints,       SHADOW,                3,  UBO_SHADOW,                          Shadow casters (cascades / spot / cube))                                    \
    X(UBOBindingPoints,       PROBES,                4,  UBO_PROBES,                          Reflection-probe boxes + layers (ProbeBlock))                               \
    X(UBOBindingPoints,       WAVES,                 5,  UBO_WAVES,                           The scene waves and their foam (WaveBlock))                                 \
    X(UBOBindingPoints,       PROBE_SKY,             6,  UBO_PROBE_SKY,                       Per probe layer: the sky its center sees as a frame reads it)               \
    X(SSBOBindingPoints,      LIGHTS,                0,  SSBO_LIGHTS,                         Scene light list (grows past the UBO size limit))                           \
    X(SSBOBindingPoints,      CLUSTER_GRID,          1,  SSBO_CLUSTER_GRID,                   Per-cluster light lists)                                                    \
    X(SSBOBindingPoints,      PARTICLES,             2,  SSBO_PARTICLES,                      Billboard particle instances)                                               \
    X(SSBOBindingPoints,      IRRADIANCE_FILL,       3,  SSBO_IRRADIANCE_FILL,                How an irradiance bake repairs the probes it refused)                       \
    X(SSBOBindingPoints,      IRRADIANCE_WALLS,      3,  SSBO_IRRADIANCE_WALLS,               Per cell of the irradiance volume its walls - no program reads both)        \
    X(SSBOBindingPoints,      STRIP_POINTS,          4,  SSBO_STRIP_POINTS,                   Particle strip points: trails)                                              \
    X(SSBOBindingPoints,      SKIN_PALETTE,          5,  SSBO_SKIN_PALETTE,                   Every skinned item palette end to end)                                      \
    X(SSBOBindingPoints,      INSTANCE_SKIN_BASE,    6,  SSBO_INSTANCE_SKIN_BASE,             Per object: its first bone in SKIN_PALETTE)                                 \
    X(SSBOBindingPoints,      INSTANCE_LOOKS,        7,  SSBO_INSTANCE_LOOKS,                 Per object: its flags and its color (shaders/opengl/include/objects.glsl))  \
    X(SSBOBindingPoints,      INSTANCE_LIGHTMAP,     8,  SSBO_INSTANCE_LIGHTMAP,              Per object: lightmap page and place (shaders/opengl/include/lightmap.glsl)) \
    X(SSBOBindingPoints,      SWELL,                 9,  SSBO_SWELL,                          The swell grids and their foam - read by the wave vertices)                 \
    X(SSBOBindingPoints,      INSTANCE_MODELS,       10, SSBO_INSTANCE_MODELS,                Per object: its model matrix)                                               \
    X(SSBOBindingPoints,      INSTANCE_BOXES,        11, SSBO_INSTANCE_BOXES,                 Per object: its world box from the CPU cull (read by the GPU cull))         \
    X(SSBOBindingPoints,      CULL_VISIBLE,          12, SSBO_CULL_VISIBLE,                   Per object: whether the last cull saw it)                                   \
    X(SSBOBindingPoints,      CULL_COMMANDS,         13, SSBO_CULL_COMMANDS,                  The culled draws: a command list per set)                                   \
    X(SSBOBindingPoints,      CULL_INSTANCES,        14, SSBO_CULL_INSTANCES,                 The culled instances: an object list per set)                               \
    X(SSBOBindingPoints,      RELIGHT_LIGHTS,        15, SSBO_RELIGHT_LIGHTS,                 The lights reaching each irradiance probe cell (the relight))               \
    X(SSBOBindingPoints,      CULL_SOURCE,           16, SSBO_CULL_SOURCE,                    The opaque batch instances the GPU cull sorts)                              \
    X(SSBOBindingPoints,      EXPOSURE_HISTOGRAM,    17, SSBO_EXPOSURE_HISTOGRAM,             The log-luminance histogram of the frame (auto-exposure))                   \
    X(SSBOBindingPoints,      SWELL_SPECTRUM,        18, SSBO_SWELL_SPECTRUM,                 The swell cascades spectra the swell is drawn from)                         \
    X(SSBOBindingPoints,      DEBUG_LINES,           19, SSBO_DEBUG_LINES,                    The frame debug lines (shaders/opengl/overlay/debug_draw))                  \
    X(SSBOBindingPoints,      CULL_LAST,             20, SSBO_CULL_LAST,                      Per object: what the last cull saw (read while this one writes))            \
    X(SSBOBindingPoints,      PROBE_SKY,             21, SSBO_PROBE_SKY,                      The same as the capture of a probe measures it)                             \
    X(SSBOBindingPoints,      WATER_BODIES,          22, SSBO_WATER_BODIES,                   Each Water: its shares of the waves and ripples and its foam)               \
    X(SSBOBindingPoints,      IRRADIANCE_VERDICT,    23, SSBO_IRRADIANCE_VERDICT,             Per irradiance probe: what a bake reads back of it)                         \
    X(SSBOBindingPoints,      DECALS,                24, SSBO_DECALS,                         The frame decals: their boxes and tints and materials (GLDecalBins))        \
    X(SSBOBindingPoints,      DECAL_MATERIALS,       25, SSBO_DECAL_MATERIALS,                The frame decal materials: factors and layer of the decal arrays)           \
    X(SSBOBindingPoints,      DECAL_CELLS,           26, SSBO_DECAL_CELLS,                    Per decal cell: a bit per decal that may reach it and its summary bits)     \
    X(SSBOBindingPoints,      OUTLINE_RIMS,          27, SSBO_OUTLINE_RIMS,                   The frame outline rims: object and width and color (GLOutlinePass))         \
    X(SSBOBindingPoints,      LEVEL_WATERS,          28, SSBO_LEVEL_WATERS,                   The waters round the eye that lie level (GLLevelWaters))                    \
    X(SSBOBindingPoints,      SNOW_DRAWN,            28, SSBO_SNOW_DRAWN,                     What of it a frame draws (GLSnow) - no program reads the waters too)        \
    X(SSBOBindingPoints,      SNOW_GROUND,           29, SSBO_SNOW_GROUND,                    What snow lies on round the eye (GLSnowGround))                             \
    X(SSBOBindingPoints,      SNOW_KNOTS,            30, SSBO_SNOW_KNOTS,                     What the surface of deep snow hangs on (GLSnow))                            \
    X(SSBOBindingPoints,      SNOW_BLOCKS,           31, SSBO_SNOW_BLOCKS,                    The cells between those (GLSnow))                                           \
    X(ShadowTextureSlots,     ATLAS_2D,              11, SHADOW_SLOT_ATLAS_2D,                Tiled 2D depth atlas (sampler2DShadow))                                     \
    X(ShadowTextureSlots,     CUBE,                  12, SHADOW_SLOT_CUBE,                    Point-light depth cubes: a layer each (samplerCubeArrayShadow))             \
    X(ShadowTextureSlots,     SUN_LAYERS,            5,  SHADOW_SLOT_SUN_LAYERS,              The sun cascades fixed casters: a layer each (sampler2DShadow))             \
    X(ShadowTextureSlots,     ATLAS_2D_RAW,          25, SHADOW_SLOT_ATLAS_2D_RAW,            The atlas uncompared (sampler2D): a unit holds one compare mode)            \
    X(DecalTextureSlots,      SURFACE,               25, DECAL_SLOT_SURFACE,                  Its normal xy + roughness + metal array - ATLAS_2D_RAW unit: likewise)      \
    X(IBLTextureSlots,        IRRADIANCE,            14, IBL_SLOT_IRRADIANCE,                 Diffuse irradiance cubemap (samplerCube))                                   \
    X(IBLTextureSlots,        PREFILTER,             15, IBL_SLOT_PREFILTER,                  Roughness-prefiltered specular cubemap (samplerCube))                       \
    X(IBLTextureSlots,        BRDF_LUT,              16, IBL_SLOT_BRDF_LUT,                   Split-sum BRDF/DFG LUT (sampler2D))                                         \
    X(IBLTextureSlots,        ENV_CUBE,              17, IBL_SLOT_ENV_CUBE,                   Sharp environment cubemap for the skybox (samplerCube))                     \
    X(WaterTextureSlots,      SHORE,                 25, WATER_SLOT_SHORE,                    Meters to what breaks the water - ATLAS_2D_RAW unit: water lays no decal)   \
    X(WaterTextureSlots,      SHORE_WATER,           0,  WATER_SLOT_SHORE_WATER,              The water height the shore draw reads (u_water) - a free unit)              \
    X(WaterTextureSlots,      SHORE_UNDER,           0,  WATER_SLOT_SHORE_UNDER,              The shore drawn under the water - what its rows read (u_under))             \
    X(WaterTextureSlots,      SHORE_OVER,            1,  WATER_SLOT_SHORE_OVER,               And the one over it (u_over))                                               \
    X(WaterTextureSlots,      SHORE_ROWS,            0,  WATER_SLOT_SHORE_ROWS,               The shore rows its columns read (u_rows))                                   \
    X(WaterTextureSlots,      RIPPLES_ABOVE,         0,  WATER_SLOT_RIPPLES_ABOVE,            The ripple fields a level is read down from (u_fields))                     \
    X(CompositeTextureSlots,  SCENE,                 0,  COMPOSITE_SLOT_SCENE,                Final post-chain color (u_hdr))                                             \
    X(CompositeTextureSlots,  BLOOM,                 1,  COMPOSITE_SLOT_BLOOM,                Bloom mip 0 (u_bloom))                                                      \
    X(CompositeTextureSlots,  GRADING,               13, COMPOSITE_SLOT_GRADING,              The color grading table (u_grading))                                        \
    X(UpscaleTextureSlots,    SOURCE,                0,  UPSCALE_SLOT_SOURCE,                 The frame the upscale reads: the composite output then EASU output)         \
    X(BloomTextureSlots,      SOURCE,                0,  BLOOM_SLOT_SOURCE,                   Downsample/upsample source (u_src))                                         \
    X(BakeTextureSlots,       SOURCE,                0,  BAKE_SLOT_SOURCE,                    The equirect (u_equirect) or the env cube (u_envCube))                      \
    X(BakeTextureSlots,       TRANSMITTANCE,         1,  BAKE_SLOT_TRANSMITTANCE,             The atmosphere transmittance table (u_transmittance))                       \
    X(BakeTextureSlots,       MULTISCATTERING,       2,  BAKE_SLOT_MULTISCATTERING,           The atmosphere multiple-scattering table (u_multiScattering))               \
    X(SkyTextureSlots,        VIEW,                  0,  SKY_SLOT_VIEW,                       The sky-view table the skybox draws the sky from (u_skyViewLut))            \
    X(CloudTextureSlots,      BODY,                  0,  CLOUD_SLOT_BODY,                     The body of the clouds a dome is drawn from (u_body))                         \
    X(CloudTextureSlots,      EDGE,                  1,  CLOUD_SLOT_EDGE,                     What frays their edges (u_edge))                                              \
    X(CloudTextureSlots,      DOMES,                 3,  CLOUD_SLOT_DOMES,                    The domes of clouds laid over a sky (u_cloudDomes))                           \
    X(CloudTextureSlots,      COVER,                 13, CLOUD_SLOT_COVER,                    Where clouds stand (u_cloudCover) - GRADING unit: the composite reads no light)\
    X(WeatherTextureSlots,    OPEN_SKY,              17, WEATHER_SLOT_OPEN_SKY,               The heights rain falls on (u_openSky) - ENV_CUBE unit: a cube stands beside it)\
    X(WeatherTextureSlots,    SHELTER,               0,  WEATHER_SLOT_SHELTER,                What keeps off what falls (u_shelter) - a free material unit)              \
    X(WeatherTextureSlots,    SNOW,                  0,  WEATHER_SLOT_SNOW,                   How high deep snow stands (u_snow) - a free material unit)                 \
    X(WeatherTextureSlots,    TRACKS,                18, WEATHER_SLOT_TRACKS,                 The tracks in the snow (u_tracks) - SCENE_COLOR unit: snow refracts none)  \
    X(WeatherTextureSlots,    TRACKS_AT,             6,  WEATHER_SLOT_TRACKS_AT,              How high what left them stood (u_tracksAt) - CLEARCOAT unit: snow has none) \
    X(SnowTextureSlots,       TOPS,                  0,  SNOW_SLOT_TOPS,                      What stands highest on a tile of the ground (u_tops) - a free unit)        \
    X(SnowTextureSlots,       GROUND,                1,  SNOW_SLOT_GROUND,                    And what does under the level (u_ground))                                  \
    X(SnowTextureSlots,       COVERS,                2,  SNOW_SLOT_COVERS,                    How often what is over it faces up (u_covers))                             \
    X(SnowTextureSlots,       LEVEL,                 3,  SNOW_SLOT_LEVEL,                     Up to where a place is ground (u_level))                                   \
    X(ParticleTextureSlots,   SPRITE,                0,  PARTICLE_SLOT_SPRITE,                What a run of particles shows (u_sprite) - a free material unit)            \
    X(DecalTextureSlots,      DEPTH,                 0,  DECAL_SLOT_DEPTH,                    The scene depth the decal boxes lay on (u_depth) - a free material unit)    \
    X(ParticleTextureSlots,   NORMAL,                1,  PARTICLE_SLOT_NORMAL,                The normal map an alpha run lights its puffs by (u_normalMap))              \
    X(ParticleTextureSlots,   SEE_THROUGH,           2,  PARTICLE_SLOT_SEE_THROUGH,           The depth of the nearest see-through surface - a free material unit)        \
    X(ParticleTextureSlots,   HALF_COLOR,            0,  PARTICLE_SLOT_HALF_COLOR,            The particles drawn at half resolution - SPRITE unit: unread then)          \
    X(ParticleTextureSlots,   HALF_DEPTH,            1,  PARTICLE_SLOT_HALF_DEPTH,            The depth they were drawn over - NORMAL unit: unread then)                  \
    X(OverlayTextureSlots,    UI_ATLAS,              0,  UI_SLOT_ATLAS,                       The UI font atlas or the empty one a run without text reads (u_tex))        \
    X(OverlayTextureSlots,    UI_IMAGE,              1,  UI_SLOT_IMAGE,                       The picture a UIImage run shows (u_image))                                  \
    X(OverlayTextureSlots,    SPLASH_LOGO,           0,  SPLASH_SLOT_LOGO,                    The splash logo (u_logo))                                                   \
    X(OverlayTextureSlots,    SPLASH_CAPTION,        1,  SPLASH_SLOT_CAPTION,                 The line at the foot of the splash (u_caption))                             \
    X(OverlayTextureSlots,    SPLASH_SHAPE,          2,  SPLASH_SLOT_SHAPE,                   How far inside the splash logo each texel is (u_shape))                     \
    X(OverlayTextureSlots,    SPLASH_GLOW,           3,  SPLASH_SLOT_GLOW,                    The splash logo blurred near and wide past its edge (u_glow))               \
    X(OverlayTextureSlots,    LOADING_PICTURE,       0,  LOADING_SLOT_PICTURE,                The loading screen picture: the engine mark or a game picture (u_picture))  \
    X(IrradianceRelightSlots, SURFELS,               0,  RELIGHT_SLOT_SURFELS,                What the irradiance probes see: u_rays for the fold and u_surfels to light) \
    X(LightmapBakeSlots,      POSITION,              0,  LIGHTMAP_BAKE_SLOT_POSITION,         Where each lightmap texel lies - w = 0 where nothing does)                  \
    X(LightmapBakeSlots,      NORMAL,                1,  LIGHTMAP_BAKE_SLOT_NORMAL,           The way each lightmap texel faces)                                          \
    X(LightmapBakeSlots,      DEPTH,                 2,  LIGHTMAP_BAKE_SLOT_DEPTH,            The maps of a fixed light - a layer a view (sampler2DArray))                \
    X(CullTextureSlots,       DEPTH,                 0,  CULL_SLOT_DEPTH,                     The scene depth the pyramid is built from (u_depth))                        \
    X(CullTextureSlots,       DEPTH_MS,              1,  CULL_SLOT_DEPTH_MS,                  The same while it is multisample (u_depthMS))                               \
    X(CullTextureSlots,       PYRAMID,               2,  CULL_SLOT_PYRAMID,                   The farthest-depth pyramid the cull tests boxes against)                    \
    X(ReflectionTextureSlots, WEIGHT,                0,  REFLECT_SLOT_WEIGHT,                 The forward pass reflection weight (rgb) + roughness (a))                   \
    X(ReflectionTextureSlots, ENV,                   1,  REFLECT_SLOT_ENV,                    That weight times the probe / sky radiance)                                 \
    X(ReflectionTextureSlots, TRACE,                 2,  REFLECT_SLOT_TRACE,                  Each pixel hit: uv + trust + the chain level its lobe spans)                \
    X(ReflectionTextureSlots, FILM,                  4,  REFLECT_SLOT_FILM,                   The same for wet ground: one each two by two pixels)                        \
    X(ReflectionTextureSlots, CHAIN,                 3,  REFLECT_SLOT_CHAIN,                  The lit scene as a filtered mip chain that a hit reads)                     \
    X(PostTextureSlots,       SCENE_COLOR,           18, POST_SLOT_SCENE_COLOR,               Scene color: refraction backdrop and a post pass source)                    \
    X(PostTextureSlots,       SCENE_DEPTH,           19, POST_SLOT_SCENE_DEPTH,               Scene depth texture)                                                        \
    X(DecalTextureSlots,      COLOR,                 19, DECAL_SLOT_COLOR,                    The decal albedo array - SCENE_DEPTH unit: unread by the forward pass)      \
    X(PostTextureSlots,       SCENE_GBUFFER,         20, POST_SLOT_SCENE_GBUFFER,             Scene G-buffer: the oct view-normal)                                        \
    X(LightmapTextureSlots,   PAGES,                 20, LIGHTMAP_SLOT_PAGES,                 Baked sky and shadows - SCENE_GBUFFER unit: unread by the forward pass)     \
    X(PostTextureSlots,       AO,                    21, POST_SLOT_AO,                        GTAO factor + octahedral bent normal)                                       \
    X(ProbeTextureSlots,      IRRADIANCE,            22, PROBE_SLOT_IRRADIANCE,               samplerCubeArray of every probe irradiance)                                 \
    X(ProbeTextureSlots,      PREFILTER,             23, PROBE_SLOT_PREFILTER,                samplerCubeArray of every probe prefilter)                                  \
    X(PostTextureSlots,       FOG_VOLUME,            24, POST_SLOT_FOG_VOLUME,                Integrated froxel fog (sampler3D) read by shaders/opengl/include/fog.glsl)  \
    X(IrradianceVolumeSlots,  SH0,                   26, IRRADIANCE_SLOT_SH0,                 Baked SH-L1 coefficient 0 (sampler3D))                                      \
    X(IrradianceVolumeSlots,  SH1,                   27, IRRADIANCE_SLOT_SH1,                 Baked SH-L1 coefficient 1 (sampler3D))                                      \
    X(IrradianceVolumeSlots,  SH2,                   28, IRRADIANCE_SLOT_SH2,                 Baked SH-L1 coefficient 2 (sampler3D))                                      \
    X(IrradianceVolumeSlots,  SH3,                   29, IRRADIANCE_SLOT_SH3,                 Baked SH-L1 coefficient 3 (sampler3D))                                      \
    X(PostTextureSlots,       AERIAL_PERSPECTIVE,    30, POST_SLOT_AERIAL_PERSPECTIVE,        The sky air in front of the view (sampler3D) read through fog.glsl)         \
    X(PostTextureSlots,       AO_DEPTH,              31, POST_SLOT_AO_DEPTH,                  GTAO linear-depth mip chain)                                                \
    X(WaterTextureSlots,      RIPPLES,               31, WATER_SLOT_RIPPLES,                  Ripple fields (sampler2DArray) - AO_DEPTH unit: GTAO is done)               \
    X(TextureSlots,           ALBEDO,                0,  MATERIAL_SLOT_ALBEDO,                Material map; the slot is also its bit in MaterialUBO.textureFlags)         \
    X(TextureSlots,           NORMAL,                1,  MATERIAL_SLOT_NORMAL,                Material map)                                                               \
    X(TextureSlots,           METALLIC_ROUGHNESS,    2,  MATERIAL_SLOT_METALLIC_ROUGHNESS,    Material map)                                                               \
    X(TextureSlots,           AO,                    3,  MATERIAL_SLOT_AO,                    Material map)                                                               \
    X(TextureSlots,           EMISSION,              4,  MATERIAL_SLOT_EMISSION,              Material map)                                                               \
    X(TextureSlots,           CLEARCOAT,             6,  MATERIAL_SLOT_CLEARCOAT,             Material map)                                                               \
    X(TextureSlots,           TRANSMISSION,          7,  MATERIAL_SLOT_TRANSMISSION,          Material map)                                                               \
    X(TextureSlots,           METALLIC,              8,  MATERIAL_SLOT_METALLIC,              Material map)                                                               \
    X(TextureSlots,           ROUGHNESS,             9,  MATERIAL_SLOT_ROUGHNESS,             Material map)                                                               \
    X(TextureSlots,           AO_METALLIC_ROUGHNESS, 10, MATERIAL_SLOT_AO_METALLIC_ROUGHNESS, Material map)                                                               \
    X(LayerTextureSlots,      COLOR,                 6,  LAYER_SLOT_COLOR,                    A layered albedo + occlusion array - CLEARCOAT unit: unread by LAYERED)     \
    X(LayerTextureSlots,      SURFACE,               7,  LAYER_SLOT_SURFACE,                  Its normal xy + roughness + metal array - TRANSMISSION unit: likewise)      \
    X(LayerTextureSlots,      COPY_FIRST,            0,  LAYER_SLOT_COPY_FIRST,               The map copied into the first channels of an array layer (u_first))         \
    X(LayerTextureSlots,      COPY_SECOND,           1,  LAYER_SLOT_COPY_SECOND,              The map packed beside it (u_second))                                        \
    X(PageTextureSlots,       LEVEL_SOURCE,          0,  PAGE_SLOT_LEVEL_SOURCE,              The level of a page the next is drawn from (u_source))                      \
    X(PreviewTextureSlots,    SOURCE,                0,  PREVIEW_SLOT_SOURCE,                 The image an editor preview pass reads (u_asset u_image u_source))          \
    X(PreviewTextureSlots,    GROUND,                1,  PREVIEW_SLOT_GROUND,                 The blurred contact shadow under a previewed asset (u_ground))              \
    X(VertexAttributes,       POSITION,              0,  ATTR_POSITION,                       Mesh-pool stream)                                                           \
    X(VertexAttributes,       NORMAL,                1,  ATTR_NORMAL,                         Mesh-pool stream)                                                           \
    X(VertexAttributes,       UV,                    2,  ATTR_UV,                             Mesh-pool stream)                                                           \
    X(VertexAttributes,       TANGENT,               3,  ATTR_TANGENT,                        Mesh-pool stream)                                                           \
    X(VertexAttributes,       INSTANCE,              4,  ATTR_INSTANCE,                       The object an instance draws: its index into the per-object buffers)        \
    X(VertexAttributes,       LIGHTMAP_UV,           5,  ATTR_LIGHTMAP_UV,                    Mesh-pool lightmap stream; static layout alone)                             \
    X(VertexAttributes,       BONES,                 8,  ATTR_BONES,                          Mesh-pool skin stream)                                                      \
    X(VertexAttributes,       WEIGHTS,               9,  ATTR_WEIGHTS,                        Mesh-pool skin stream)                                                      \
    X(UIAttributes,           RECT,                  0,  UI_ATTR_RECT,                        A UI quad: its top-left and bottom-right corners in screen px)              \
    X(UIAttributes,           UV,                    1,  UI_ATTR_UV,                          Its texture coordinates at those corners)                                   \
    X(UIAttributes,           TOP,                   2,  UI_ATTR_TOP,                         The fill along its top edge)                                                \
    X(UIAttributes,           BOTTOM,                3,  UI_ATTR_BOTTOM,                      And along its bottom)                                                       \
    X(UIAttributes,           BORDER,                4,  UI_ATTR_BORDER,                      Its border color)                                                           \
    X(UIAttributes,           STYLE,                 5,  UI_ATTR_STYLE,                       Corner radius + border width + image)                                       \
    X(FragmentOutputs,        COLOR,                 0,  OUT_COLOR,                           The lit HDR color)                                                          \
    X(FragmentOutputs,        GBUFFER,               1,  OUT_GBUFFER,                         View normal and what decals land on (scene_gbuffer.glsl))                   \
    X(FragmentOutputs,        REFLECT_WEIGHT,        2,  OUT_REFLECT_WEIGHT,                  The environment reflection weight (rgb) + roughness (a))                    \
    X(FragmentOutputs,        REFLECT_ENV,           3,  OUT_REFLECT_ENV,                     That weight times the probe / sky radiance)                                 \
    X(ComputeGroups,          IMAGE,                 8,  GROUP_IMAGE,                         Edge of a square group over a 2D image or a froxel slice)                   \
    X(ComputeGroups,          CLUSTERS,              64, GROUP_CLUSTERS,                      Clusters culled per group)                                                  \
    X(ComputeGroups,          DECALS,                64, GROUP_DECALS,                        Invocations sharing the cells of one decal)                                 \
    X(ComputeGroups,          CULL,                  64, GROUP_CULL,                          Instances the GPU occlusion cull sorts per group)                           \
    X(ComputeGroups,          FILL,                  64, GROUP_FILL,                          Refused irradiance probes filled per group)                                 \
    X(ComputeGroups,          FOLD,                  8,  GROUP_FOLD,                          Surfels of an irradiance probe made per group and axis)                     \
    X(ComputeGroups,          RIPPLE_FFT,            256, GROUP_RIPPLE_FFT,                   A butterfly each across a ripple field line: half its texels)               \
    X(ComputeGroups,          SWELL_FFT,             32, GROUP_SWELL_FFT,                     A butterfly each across a line of a swell cascade: half its texels)

/**
 * @brief The fixed contract between the OpenGL backend and its GLSL shaders.
 *
 * The shaders repeat no number: shaderConstants writes each into every stage's prelude.
 */
namespace GLBindings {

#define VKM_GL_BINDING_CONSTANT(group, name, value, glsl, doc) \
    namespace group { constexpr uint32_t name = value; }
    VKM_GL_BINDINGS(VKM_GL_BINDING_CONSTANT)
#undef VKM_GL_BINDING_CONSTANT

    namespace ComputeGroups {
        /**
         * @brief How many groups of @p size cover @p extent invocations.
         *
         * @param extent Invocations wanted along one axis.
         * @param size   The group's size along it.
         * @return Groups to dispatch; the shader discards the overhang.
         */
        constexpr uint32_t covering(uint32_t extent, uint32_t size) {
            return (extent + size - 1) / size;
        }
    } // namespace ComputeGroups

    /**
     * @brief The highest texture unit the table numbers.
     *
     * OpenGL guarantees 16 a stage; the numbering relies on the 32 or more desktop drivers report, and GLBackend::init refuses a device with too few.
     *
     * @return The largest unit of every family named Slots.
     */
    constexpr uint32_t highestTextureUnit() {
        uint32_t highest = 0;
#define VKM_GL_BINDING_UNIT(group, name, value, glsl, doc)                                       \
        if (std::string_view(#group).find("Slots") != std::string_view::npos)                   \
            highest = std::max(highest, uint32_t{value});
        VKM_GL_BINDINGS(VKM_GL_BINDING_UNIT)
#undef VKM_GL_BINDING_UNIT
        return highest;
    }

    /**
     * @brief The highest storage-buffer binding point the table numbers.
     *
     * OpenGL guarantees eight; GLBackend::init refuses a device with too few.
     *
     * @return The largest SSBOBindingPoints value.
     */
    constexpr uint32_t highestSSBOBinding() {
        uint32_t highest = 0;
#define VKM_GL_BINDING_SSBO(group, name, value, glsl, doc) \
        if (std::string_view(#group) == "SSBOBindingPoints") highest = std::max(highest, uint32_t{value});
        VKM_GL_BINDINGS(VKM_GL_BINDING_SSBO)
#undef VKM_GL_BINDING_SSBO
        return highest;
    }

    static_assert(highestSSBOBinding() < 32, "Desktop drivers that have 32 storage-buffer binding points would be refused");

    // The boundaries between the families, checked: a unit goes wrong only by meeting another.
    static_assert(
        TextureSlots::AO_METALLIC_ROUGHNESS < ShadowTextureSlots::ATLAS_2D,
        "Material maps would overlap the shadow atlas slot"
    );
    static_assert(
        TextureSlots::EMISSION < ShadowTextureSlots::SUN_LAYERS
            && ShadowTextureSlots::SUN_LAYERS < TextureSlots::CLEARCOAT,
        "The sun's layers take the one unit the material maps leave free"
    );
    static_assert(
        ShadowTextureSlots::CUBE > ShadowTextureSlots::ATLAS_2D,
        "The point-light cubes would overlap the 2D shadow atlas"
    );
    static_assert(
        ShadowTextureSlots::CUBE < IBLTextureSlots::IRRADIANCE,
        "The point-light cubes would overlap the IBL texture slots"
    );
    static_assert(
        IBLTextureSlots::ENV_CUBE < PostTextureSlots::SCENE_COLOR,
        "The IBL set would overlap the post-process inputs"
    );
    static_assert(
        PostTextureSlots::AO < ProbeTextureSlots::IRRADIANCE,
        "The post inputs would overlap the reflection-probe arrays"
    );
    static_assert(
        ProbeTextureSlots::PREFILTER < PostTextureSlots::FOG_VOLUME,
        "The probe arrays would overlap the fog volume"
    );
    static_assert(
        PostTextureSlots::FOG_VOLUME < ShadowTextureSlots::ATLAS_2D_RAW,
        "The fog volume would overlap the raw shadow atlas"
    );
    static_assert(
        ShadowTextureSlots::ATLAS_2D_RAW < IrradianceVolumeSlots::SH0,
        "The raw shadow atlas would overlap the irradiance volume"
    );
    static_assert(
        IrradianceVolumeSlots::SH3 < PostTextureSlots::AERIAL_PERSPECTIVE,
        "The irradiance volume would overlap the aerial-perspective volume"
    );
    static_assert(
        PostTextureSlots::AERIAL_PERSPECTIVE < PostTextureSlots::AO_DEPTH,
        "The aerial-perspective volume would overlap the GTAO depth chain"
    );

} // namespace GLBindings

} // namespace Vkm::Engine
