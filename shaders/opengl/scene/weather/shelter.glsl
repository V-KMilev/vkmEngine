/** What stands in the way of what falls. It needs camera.glsl, shadows.glsl and u_kind first. */

layout(binding = WEATHER_SLOT_SHELTER) uniform sampler2DArray u_shelter;  ///< Read while u_shadow.openSky (shaders/opengl/scene/weather/shelter).
uniform vec2 u_shelterMiddle;  ///< As that step was given them.
uniform vec2 u_shelterToward;

/// Over how much of its height the shadow of a house ends, in meters.
const float LEE_ENDS = 0.5;

const int DRIVEN    = 0;
const int IN_EDDIES = 1;

/// The share of @p stream that comes to @p p, past what stands in its way.
float comesTo(vec3 p, int stream) {
    if (u_shadow.openSky == 0) return 1.0;
    const vec2 off = p.xz - u_shelterMiddle;
    const vec2 at  = vec2(dot(off, u_shelterToward), dot(off, vec2(-u_shelterToward.y, u_shelterToward.x)));
    const vec3 uvw = vec3(at / (SHELTER_TEXEL * float(SHELTER_RES)) + 0.5, u_kind == WEATHER_FLAKES ? 1.0 : 0.0);
    const vec4 under = stream == DRIVEN ? textureGather(u_shelter, uvw, 0) : textureGather(u_shelter, uvw, 1);
    const float over = p.y - u_camera.cameraPosition.y - max(max(under.x, under.y), max(under.z, under.w));
    return smoothstep(0.0, LEE_ENDS, over);
}
