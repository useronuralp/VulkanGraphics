#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "ptSceneCommon.glsl"

// Runs once per ray, for the nearest triangle it hit. The hardware tells us *which* triangle (instance,
// geometry, primitive index) and where on it (barycentrics), but not its vertex data: that we fetch ourselves.

layout(location = 0) rayPayloadInEXT HitInfo payload;

// GPU pointers (GL_EXT_buffer_reference): a block type you construct from a 64-bit address and then index
// like an array. buffer_reference_align = 4 because our addresses are only float-aligned (they point into the
// middle of the model's VBO/IBO); the default assumes 16.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer FloatArray
{
    float v[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer UintArray
{
    uint v[];
};

// One per mesh. Must match GeometryRecord in AccelerationStructure.h.
struct GeometryRecord
{
    uint64_t vertexAddress;      // this mesh's first vertex
    uint64_t indexAddress;       // this mesh's first index; indices count from 0 within the mesh
    uint     vertexStrideFloats; // floats per vertex; position is the first 3
    uint     padding0;
    uint     padding1;
    uint     padding2;
};

layout(set = 0, binding = 2, std430) readonly buffer GeometryTable
{
    GeometryRecord records[];
}
uGeometry;

void main()
{
    // Which mesh: the instance says where its model's records start, the geometry index says which mesh
    // within the model's BLAS.
    uint           recordIndex = gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT;
    GeometryRecord geometry    = uGeometry.records[recordIndex];

    UintArray  indices  = UintArray(geometry.indexAddress);
    FloatArray vertices = FloatArray(geometry.vertexAddress);

    // Which triangle: gl_PrimitiveID counts triangles from the start of this geometry.
    vec3 worldPosition[3];
    for (int corner = 0; corner < 3; corner++)
    {
        uint vertex = indices.v[3 * gl_PrimitiveID + corner];
        uint first  = vertex * geometry.vertexStrideFloats;
        vec3 local  = vec3(vertices.v[first], vertices.v[first + 1], vertices.v[first + 2]);

        // gl_ObjectToWorldEXT is the 3x4 transform we wrote into this TLAS instance. Transforming the corners
        // and then taking the cross product stays correct under non-uniform scale, which transforming a
        // normal with the same matrix wouldn't.
        worldPosition[corner] = gl_ObjectToWorldEXT * vec4(local, 1.0);
    }

    vec3 normal = cross(worldPosition[1] - worldPosition[0], worldPosition[2] - worldPosition[0]);
    normal      = dot(normal, normal) > 0.0 ? normalize(normal) : -gl_WorldRayDirectionEXT; // degenerate triangle: no direction

    // Face culling is off (we hit both sides), so flip the normal towards where the ray came from.
    if (dot(normal, gl_WorldRayDirectionEXT) > 0.0)
    {
        normal = -normal;
    }

    payload.normal         = normal;
    payload.hitT           = gl_HitTEXT;
    payload.geometryRecord = recordIndex;
    payload.instanceIndex  = gl_InstanceID;
}
