/** Projects an instance for the eye: a viewmodel mesh (Mesh::seenBy) into the nearest share of depth (GLDepth::VIEWMODEL_SHARE). Needs instancing.glsl and camera.glsl first. The prepass and the forward pass both project by eyeClip, so that their depths agree to the bit (GLDepth::EYE_TEST_EQUAL). */

bool instanceIsViewmodel() {
    return objectIsViewmodel(instanceObject());
}

vec4 eyeClip(vec4 worldPos) {
    return clipOnLayer(instanceIsViewmodel(), worldPos);
}
