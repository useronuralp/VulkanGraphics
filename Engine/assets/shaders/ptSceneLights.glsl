// The emissive light-sampling tables, shared by ptScene.rgen and ptScene.rchit. Must match EmissiveLights.h.
// Reached through GPU addresses in the push constants (GL_EXT_buffer_reference), not descriptors: two of them are
// rewritten every frame into a different buffer per frame in flight, and an address can simply change per frame.

#extension GL_EXT_buffer_reference : require

// One per TLAS instance, indexed by gl_InstanceID.
struct InstanceRecord
{
    vec4  emission;       // rgb: the object's emission override; 0 = its materials' emission applies
    uint  triangleOffset; // its first EmissiveTriangleRecord, or NOT_A_LIGHT
    float selectionPdf;   // probability that emitter sampling picks this object
    uint  padding0;
    uint  padding1;
};

// One per light-emitting object, in the order emitter sampling picks from.
struct EmissiveInstanceRecord
{
    vec4  objectToWorldRow0; // the instance transform, row by row (raygen has no gl_ObjectToWorldEXT)
    vec4  objectToWorldRow1;
    vec4  objectToWorldRow2;
    vec4  emission;
    uint  triangleOffset;
    uint  triangleCount;
    float cdf;          // running sum of selectionPdf, this record included
    float selectionPdf;
};

// One per triangle of a light-emitting object, mesh by mesh, in each mesh's triangle order.
struct EmissiveTriangleRecord
{
    float cdf;            // running sum of probability within its object, this record included
    float probability;    // chance this triangle is picked once its object has been
    uint  geometryRecord; // which mesh: index into the geometry table
    uint  primitive;      // which triangle of that mesh
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer InstanceRecords
{
    InstanceRecord v[];
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer EmissiveInstances
{
    EmissiveInstanceRecord v[];
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer EmissiveTriangles
{
    EmissiveTriangleRecord v[];
};

const uint NOT_A_LIGHT = 0xFFFFFFFFu;

// An object's emission override replaces its materials' emission; without one, the material's applies.
vec3 EffectiveEmission(vec3 objectOverride, vec3 material)
{
    return dot(objectOverride, vec3(1.0)) > 0.0 ? objectOverride : material;
}
