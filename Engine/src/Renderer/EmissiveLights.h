#pragma once
#include "core.h"

#include <cstddef>
#include <vulkan/vulkan.h>

class Buffer;
class StaticMeshObject;
struct GeometryRecord;

// GPU records. Layouts must match ptSceneLights.glsl (std430, offsets in the comments).

// One per TLAS instance, indexed by gl_InstanceID. Rewritten every frame (emission can be edited live).
struct InstanceRecord
{
    glm::vec4 Emission;       // @0  rgb: the object's emission override (radiance); 0 = use its materials' emission
    uint32_t  TriangleOffset; // @16 its first EmissiveTriangleRecord, or kNotALight
    float     SelectionPdf;   // @20 probability that light sampling picks this object (0 = never)
    uint32_t  Padding[2];     // @24
};
static_assert(sizeof(InstanceRecord) == 32, "Must match InstanceRecord in ptSceneLights.glsl");

// One per light-emitting object, in the order light sampling picks from. Rewritten every frame (objects move).
struct EmissiveInstanceRecord
{
    glm::vec4 ObjectToWorldRows[3]; // @0  the instance's 3x4 transform, row by row (raygen has no gl_ObjectToWorldEXT)
    glm::vec4 Emission;             // @48 same as its InstanceRecord
    uint32_t  TriangleOffset;       // @64 first EmissiveTriangleRecord
    uint32_t  TriangleCount;        // @68
    float     Cdf;                  // @72 running sum of SelectionPdf, this record included
    float     SelectionPdf;         // @76
};
static_assert(sizeof(EmissiveInstanceRecord) == 80, "Must match EmissiveInstanceRecord in ptSceneLights.glsl");

// One per triangle of a light-emitting object, in model triangle order (mesh by mesh), so the record of the
// triangle a ray hit is at TriangleOffset + GeometryRecord::FirstTriangle + gl_PrimitiveID. Built once.
struct EmissiveTriangleRecord
{
    float    Cdf;            // @0  running sum of Probability within the object, this record included
    float    Probability;    // @4  chance this triangle is picked, once its object has been
    uint32_t GeometryRecord; // @8  which mesh: index into the geometry table
    uint32_t Primitive;      // @12 which triangle of that mesh
};
static_assert(sizeof(EmissiveTriangleRecord) == 16, "Must match EmissiveTriangleRecord in ptSceneLights.glsl");

// -------------------------------------------------------------------------------------------------
// EmissiveLights
// -------------------------------------------------------------------------------------------------
// The tables that let the path tracer sample emissive surfaces directly: next event estimation for area lights.
// Picking a point to send a shadow ray to takes two choices:
//   1. which object: in proportion to how much light it gives off (emitted radiance x surface area)
//   2. which triangle of it: in proportion to the triangle's share of the object's emitted power
// then a uniform point on that triangle. The probability of having picked that point, converted to "per unit
// solid angle" as seen from the shaded point, is what the light sample is divided by and what MIS weighs.
//
// The per-triangle part is in object space, so it never changes; the per-object part depends on the transform
// (scale changes area) and on the emission (editable in ImGui), so it's rewritten every frame, into one buffer
// per frame in flight. The shaders reach all three tables through buffer device addresses in push constants.
// -------------------------------------------------------------------------------------------------
class EmissiveLights
{
   public:
    static constexpr uint32_t kNotALight = 0xFFFFFFFFu;

    enum class LightKind : uint8_t
    {
        None,     // never emits: no triangle table
        Override, // its emission comes from StaticMeshObject::SetEmission: same radiance everywhere, weight by area
        Material, // emissive glTF materials only: weight by area x the material's emitted brightness
    };

    // InObjects: the TLAS instances, in instance order. InFirstRecords: each object's first GeometryRecord.
    EmissiveLights(
        const std::vector<Ref<StaticMeshObject>>& InObjects,
        const std::vector<uint32_t>&              InFirstRecords,
        const std::vector<LightKind>&             InKinds,
        const std::vector<GeometryRecord>&        InRecords,
        uint32_t                                  InFramesInFlight);
    ~EmissiveLights();

    EmissiveLights(const EmissiveLights&)            = delete;
    EmissiveLights& operator=(const EmissiveLights&) = delete;

    // Writes this frame's InstanceRecords and EmissiveInstanceRecords from the objects' current transforms and
    // emission. Call before recording the frame that reads them.
    void Update(uint32_t InFrame);

    VkDeviceAddress GetInstanceRecords(uint32_t InFrame) const;
    VkDeviceAddress GetEmissiveInstances(uint32_t InFrame) const;
    VkDeviceAddress GetEmissiveTriangles() const;

    // Number of EmissiveInstanceRecords light sampling may pick from after the last Update; 0 = nothing emits.
    uint32_t GetActiveLightCount() const
    {
        return _ActiveLightCount;
    }
    size_t GetLightObjectCount() const
    {
        return _Sources.size();
    }
    size_t GetTriangleCount() const
    {
        return _TriangleCount;
    }

   private:
    struct LightSource
    {
        size_t   Object;         // index into _Objects
        uint32_t TriangleOffset; // first EmissiveTriangleRecord
        uint32_t TriangleCount;
        float    ObjectArea;     // total surface area in object space
        float    MaterialPower;  // sum of area x material emission brightness, in object space
    };

    std::vector<Ref<StaticMeshObject>> _Objects;
    std::vector<LightSource>           _Sources;
    Unique<Buffer>                     _Triangles;
    std::vector<Unique<Buffer>>        _FrameBuffers;            // [InstanceRecord x objects][EmissiveInstanceRecord x sources]
    VkDeviceSize                       _EmissiveInstancesOffset = 0;
    size_t                             _TriangleCount           = 0;
    uint32_t                           _ActiveLightCount        = 0;
};
