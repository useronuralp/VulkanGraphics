#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require

#include "ptSceneCommon.glsl"

// Runs when a ray reaches tMax without hitting anything. Raygen decides what that means (sky colour, etc.).
layout(location = 0) rayPayloadInEXT HitInfo payload;

void main()
{
    payload.hitT = -1.0;
}
