// Shared by ptScene.rchit and ptScene.rahit: finding the triangle a ray hit, its vertex data and its material.
// The hardware tells a hit shader *which* triangle it is (instance, geometry, primitive index) and *where* on it
// (barycentrics), but not its vertex data or material: those we fetch ourselves, through the geometry table.

#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_nonuniform_qualifier : require

// GPU pointers (GL_EXT_buffer_reference): a block type you construct from a 64-bit address and then index like
// an array. buffer_reference_align = 4 because our addresses are only float-aligned (they point into the middle
// of a model's VBO/IBO); the default assumes 16.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer FloatArray
{
    float v[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer UintArray
{
    uint v[];
};

// One per mesh. Must match GeometryRecord in AccelerationStructure.h (std430, 96 bytes).
struct GeometryRecord
{
    uint64_t vertexAddress;      // this mesh's first vertex
    uint64_t indexAddress;       // this mesh's first index; indices count from 0 within the mesh
    uint     vertexStrideFloats; // floats per vertex; position is the first 3
    int      uvOffset;           // float offset of the UV in a vertex, -1 = none
    int      normalOffset;       // float offset of the normal in a vertex, -1 = none
    uint     alphaMode;          // 0 opaque, 1 mask, 2 blend (treated as mask)

    vec4  baseColorFactor;
    vec4  emissiveFactor;           // rgb used
    uint  baseColorTexture;         // indices into uTextures
    uint  normalTexture;
    uint  metallicRoughnessTexture; // glTF packing: roughness in G, metallic in B
    float metallicFactor;
    float roughnessFactor;
    float alphaCutoff;
    uint  firstTriangle; // this mesh's first triangle, counted over the whole model
    uint  padding0;
};

layout(set = 0, binding = 2, std430) readonly buffer GeometryTable
{
    GeometryRecord records[];
}
uGeometry;

// Every material texture of the scene in one array ("bindless"). A ray can hit any mesh, so all of them must be
// reachable at once; the geometry record says which entries belong to the mesh that was hit.
layout(set = 0, binding = 3) uniform sampler2D uTextures[];

// Which mesh a hit shader is running for: the instance says where its model's records start, the geometry index
// says which mesh within the model's BLAS. (Hit shaders only: raygen has no current instance.)
#define CURRENT_RECORD_INDEX (gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT)

// The three vertex indices of a triangle. gl_PrimitiveID counts triangles from the start of the geometry.
uvec3 TriangleIndices(GeometryRecord geometry, uint primitive)
{
    UintArray indices = UintArray(geometry.indexAddress);
    return uvec3(indices.v[3 * primitive], indices.v[3 * primitive + 1], indices.v[3 * primitive + 2]);
}

vec3 VertexVec3(GeometryRecord geometry, uint vertex, int offset)
{
    FloatArray vertices = FloatArray(geometry.vertexAddress);
    uint       first    = vertex * geometry.vertexStrideFloats + uint(offset);
    return vec3(vertices.v[first], vertices.v[first + 1], vertices.v[first + 2]);
}

vec2 VertexVec2(GeometryRecord geometry, uint vertex, int offset)
{
    FloatArray vertices = FloatArray(geometry.vertexAddress);
    uint       first    = vertex * geometry.vertexStrideFloats + uint(offset);
    return vec2(vertices.v[first], vertices.v[first + 1]);
}

// The hit attributes of a triangle hit are two barycentric weights (of vertices 1 and 2); vertex 0 gets the rest.
vec3 Barycentrics(vec2 attributes)
{
    return vec3(1.0 - attributes.x - attributes.y, attributes.x, attributes.y);
}

// nonuniformEXT: neighbouring rays may read different textures, and the hardware has to be told so.
// Ray tracing shaders have no screen-space derivatives to pick a mip level from, so we always read mip 0; over
// many accumulated frames the jittered samples average out the aliasing that causes.
vec4 SampleTexture(uint index, vec2 uv)
{
    return textureLod(uTextures[nonuniformEXT(index)], uv, 0.0);
}

// The model loader stores metallic-roughness textures in an *_SRGB format, so sampling applies the sRGB decode
// curve to data that was never colour. Applying the encode curve undoes it and recovers the stored values.
vec3 LinearToSRGB(vec3 linear)
{
    vec3 low  = linear * 12.92;
    vec3 high = 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055;
    return mix(high, low, lessThanEqual(linear, vec3(0.0031308)));
}
