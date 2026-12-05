#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require

#include "ptSceneCommon.glsl"

// Miss record MISS_SHADOW. A shadow ray asks one question: is the light visible from here? Raygen sets the
// payload to 0 and traces with "skip closest hit, stop at the first hit". If anything is in the way, nothing
// writes the payload and it stays 0. Only a ray that gets all the way out reaches this shader, which sets it to 1.
layout(location = PAYLOAD_SHADOW) rayPayloadInEXT uint shadowVisible;

void main()
{
    shadowVisible = 1u;
}
