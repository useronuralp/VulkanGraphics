// Push constants of the scene ray tracing pipeline, shared by ptScene.rgen and ptScene.rchit (the pipeline's push
// constant range covers both stages). Must match TracePushConstants in PathTracer.h; the first 96 bytes are the
// same as ptCornell.comp's block.

#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require

layout(push_constant) uniform TraceParams
{
    mat4  cameraToWorld; // @0   inverse view: columns 0-2 = camera axes, column 3 = camera position
    vec2  tanHalfFov;    // @64  half-extent of the image plane at distance 1 (x = horizontal, y = vertical)
    uint  frameIndex;    // @72  never resets: seeds the random numbers
    uint  sampleCount;   // @76  samples already averaged into the image; 0 = overwrite
    uint  maxBounces;    // @80  scattering events per path
    uint  viewMode;      // @84  VulkanPathTracer::ViewMode
    float skyIntensity;  // @88  multiplier on SkyRadiance
    float fireflyClamp;  // @92  max luminance of one path's result; 0 = off (unbiased)
    vec4  sunDirection;  // @96  xyz: unit vector towards the sun; w: cos(angular radius)
    vec4  sunIrradiance; // @112 rgb: irradiance facing the sun (colour * intensity), 0 = no sun;
                         //      w: solid angle of the sun's disc in steradians, 0 = a point-like (delta) sun
    float indirectMinRoughness; // @128 roughness floor after the first bounce (path regularisation), 0 = off
    uint  padding0;
    uint  padding1;
    uint  padding2;
    // Emissive light sampling tables (ptSceneLights.glsl), by GPU address. The first two are this frame's copies.
    uint64_t instanceRecords;       // @144 InstanceRecord per TLAS instance
    uint64_t emissiveInstances;     // @152 EmissiveInstanceRecord per light-emitting object
    uint64_t emissiveTriangles;     // @160 EmissiveTriangleRecord per triangle of those objects
    uint     emissiveInstanceCount; // @168 0 = nothing emits: skip emitter sampling
    uint     padding3;
} pc;
