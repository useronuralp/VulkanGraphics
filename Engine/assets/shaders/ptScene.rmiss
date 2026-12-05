#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require

#include "ptSceneCommon.glsl"

// Miss record MISS_SURFACE: a camera or bounce ray reached tMax without hitting anything. Raygen decides what
// that means (sky radiance, debug background).
layout(location = PAYLOAD_SURFACE) rayPayloadInEXT HitInfo payload;

void main()
{
    payload.hitT = -1.0;
}
