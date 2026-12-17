#pragma once
#include "core.h"

#include <cstddef>
#include <vulkan/vulkan.h>

class Buffer;
class Model;
struct RayTracingContext;

// -------------------------------------------------------------------------------------------------
// AccelerationStructure
// -------------------------------------------------------------------------------------------------
// The GPU's search structure for ray traversal: a BVH (bounding volume hierarchy), i.e. boxes nested inside
// boxes down to individual triangles, so a ray only tests the few triangles whose boxes it passes through.
//
//   BLAS (bottom level): the triangles of one Model, in the model's own local space. Expensive to build,
//                        so built once per Model and shared by every object that uses it.
//   TLAS (top level):    a BVH over *instances*. An instance = (address of a BLAS, 3x4 transform, a few IDs).
//                        The TLAS is the scene: a ray walks the TLAS, gets transformed into the instance's
//                        local space, then walks that instance's BLAS down to a triangle.
//
// An acceleration structure is a typed view into a buffer the app allocates. This class owns both. Its
// contents are written by a GPU build command (BuildBottomLevel / BuildTopLevel below), never uploaded.
// -------------------------------------------------------------------------------------------------
class AccelerationStructure
{
   public:
    AccelerationStructure(const RayTracingContext& InRT, VkAccelerationStructureTypeKHR InType, VkDeviceSize InSize);
    ~AccelerationStructure();

    AccelerationStructure(const AccelerationStructure&)            = delete;
    AccelerationStructure& operator=(const AccelerationStructure&) = delete;

    VkAccelerationStructureKHR GetHandle() const
    {
        return _Handle;
    }
    // What a TLAS instance stores to point at this BLAS.
    VkDeviceAddress GetDeviceAddress() const
    {
        return _DeviceAddress;
    }
    VkDeviceSize GetSize() const
    {
        return _Size;
    }

   private:
    const RayTracingContext&   _RT;
    Unique<Buffer>             _Storage;
    VkAccelerationStructureKHR _Handle        = VK_NULL_HANDLE;
    VkDeviceAddress            _DeviceAddress = 0;
    VkDeviceSize               _Size          = 0;
};

// Everything a hit shader needs about the mesh it hit: where its vertices are and what its material is. One
// record per BLAS geometry (= per Mesh). A TLAS instance's custom index is the position of its model's first
// record, so hit shaders find theirs at gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT.
// Layout must match GeometryRecord in ptSceneGeometry.glsl (std430; offsets in the comments).
struct GeometryRecord
{
    // ── Geometry ──
    VkDeviceAddress VertexAddress;      // @0   this mesh's first vertex
    VkDeviceAddress IndexAddress;       // @8   this mesh's first index; indices count from 0 within the mesh
    uint32_t        VertexStrideFloats; // @16  floats per vertex. Position is always the first 3.
    int32_t         UVOffset;           // @20  float offset of the UV inside a vertex, -1 = none
    int32_t         NormalOffset;       // @24  float offset of the normal inside a vertex, -1 = none
    uint32_t        AlphaMode;          // @28  MaterialParams::AlphaMode; anything but Opaque gets alpha-tested

    // ── Material: glTF metallic-roughness. Texture values are multiplied by the factors ──
    glm::vec4 BaseColorFactor;          // @32
    glm::vec4 EmissiveFactor;           // @48  rgb used
    uint32_t  BaseColorTexture;         // @64  indices into the path tracer's scene texture array,
    uint32_t  NormalTexture;            // @68  filled in by VulkanPathTracer (BuildBottomLevel leaves them 0)
    uint32_t  MetallicRoughnessTexture; // @72  glTF packing: roughness in G, metallic in B
    float     MetallicFactor;           // @76
    float     RoughnessFactor;          // @80
    float     AlphaCutoff;              // @84
    uint32_t  FirstTriangle;            // @88  this mesh's first triangle, counted over the whole model (mesh order)
    uint32_t  Padding;                  // @92
};
static_assert(sizeof(GeometryRecord) == 96, "Must match GeometryRecord in ptSceneGeometry.glsl");
static_assert(offsetof(GeometryRecord, BaseColorFactor) == 32 && offsetof(GeometryRecord, BaseColorTexture) == 64 &&
                  offsetof(GeometryRecord, AlphaCutoff) == 84 && offsetof(GeometryRecord, FirstTriangle) == 88,
              "Must match GeometryRecord in ptSceneGeometry.glsl");

// Builds one BLAS with one geometry per Mesh of InModel, and appends one GeometryRecord per geometry to
// OutRecords, in the same order. Both come out of one function so the geometry index a hit shader sees and
// the record it looks up can't get out of step. Everything but the texture indices is filled in.
// Meshes whose material isn't opaque are left non-OPAQUE in the BLAS, so the any-hit shader alpha-tests them.
// Blocks until the GPU has finished the build.
Unique<AccelerationStructure> BuildBottomLevel(
    const RayTracingContext& InRT, const Model& InModel, const std::string& InDebugName, std::vector<GeometryRecord>& OutRecords);

// -------------------------------------------------------------------------------------------------
// TopLevelAccelerationStructure
// -------------------------------------------------------------------------------------------------
// The TLAS, rebuilt inside the frame's command buffer whenever an object moves. Only instances (transform + BLAS
// address) change, so rebuilding is cheap: the BLASes, which hold the triangles, are untouched.
//
// What it owns, and why:
//   the acceleration structure: created once at the maximum instance count, rebuilt in place. Its handle never
//                               changes, so the descriptor pointing at it never needs rewriting.
//   scratch memory:             kept, since every rebuild needs the same amount.
//   one instance buffer per frame in flight: the CPU writes this frame's instance list while the GPU may still be
//                               building from an earlier frame's.
// -------------------------------------------------------------------------------------------------
class TopLevelAccelerationStructure
{
   public:
    TopLevelAccelerationStructure(const RayTracingContext& InRT, uint32_t InMaxInstances, uint32_t InFramesInFlight);
    ~TopLevelAccelerationStructure();

    TopLevelAccelerationStructure(const TopLevelAccelerationStructure&)            = delete;
    TopLevelAccelerationStructure& operator=(const TopLevelAccelerationStructure&) = delete;

    // Records a full rebuild from InInstances, with the barriers that order it against the rays traced before
    // and after it. InFrame picks the instance buffer (EngineInternal::GetFrameSync().CurrentBufferIndex).
    void RecordBuild(VkCommandBuffer InCmd, uint32_t InFrame, const std::vector<VkAccelerationStructureInstanceKHR>& InInstances);

    VkAccelerationStructureKHR GetHandle() const;
    VkDeviceSize               GetSize() const;

   private:
    const RayTracingContext&      _RT;
    uint32_t                      _MaxInstances = 0;
    Unique<AccelerationStructure> _AccelerationStructure;
    Unique<Buffer>                _Scratch;
    VkDeviceAddress               _ScratchAddress = 0;
    std::vector<Unique<Buffer>>   _InstanceBuffers;
};
