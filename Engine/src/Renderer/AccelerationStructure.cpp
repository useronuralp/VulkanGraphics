#include "AccelerationStructure.h"

#include "Buffer.h"
#include "CommandBuffer.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Mesh.h"
#include "Model.h"
#include "RayTracingContext.h"
#include "VulkanContext.h"

#include <cstdio>

namespace
{
std::string Megabytes(VkDeviceSize InBytes)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f MB", static_cast<double>(InBytes) / (1024.0 * 1024.0));
    return text;
}

// Runs one acceleration-structure build to completion. Both levels go through here: they only differ in what
// the geometry descriptions point at (triangles vs. instances).
//   InGeometries: where the input data lives and what format it's in
//   InRanges:     one per geometry: how much of that data to use (counts and offsets)
Unique<AccelerationStructure> BuildAndWait(
    const RayTracingContext&                                     InRT,
    VkAccelerationStructureTypeKHR                               InType,
    const std::vector<VkAccelerationStructureGeometryKHR>&       InGeometries,
    const std::vector<VkAccelerationStructureBuildRangeInfoKHR>& InRanges,
    VkDeviceSize&                                                OutScratchSize)
{
    ENSURE(InGeometries.size() == InRanges.size(), "One build range per geometry.");

    // ── 1. Describe the build ──
    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
    buildInfo.type          = InType;
    buildInfo.flags         = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR; // static scene: spend build time, get faster rays
    buildInfo.mode          = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;            // from scratch (UPDATE would refit an existing one)
    buildInfo.geometryCount = static_cast<uint32_t>(InGeometries.size());
    buildInfo.pGeometries   = InGeometries.data();

    // ── 2. Ask how big the result and the build's working memory will be ──
    // The driver only needs the shapes of the inputs here (formats, counts), not their contents, so no
    // addresses are read yet. maxPrimitiveCounts = triangles per geometry for a BLAS, instances for a TLAS.
    std::vector<uint32_t> maxPrimitiveCounts;
    maxPrimitiveCounts.reserve(InRanges.size());
    for (const auto& range : InRanges)
    {
        maxPrimitiveCounts.push_back(range.primitiveCount);
    }

    VkAccelerationStructureBuildSizesInfoKHR sizes{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
    InRT.Fn.vkGetAccelerationStructureBuildSizesKHR(InRT.Device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo, maxPrimitiveCounts.data(), &sizes);

    // ── 3. The acceleration structure: a buffer of accelerationStructureSize bytes plus a handle viewing it ──
    auto accelerationStructure = make_u<AccelerationStructure>(InRT, InType, sizes.accelerationStructureSize);

    // ── 4. Scratch: the build's temporary working memory, garbage once the build is done ──
    // Its *address* must be a multiple of minAccelerationStructureScratchOffsetAlignment (128 on an RTX 4090).
    // A buffer's base address isn't guaranteed to be aligned that strictly, so allocate one alignment's worth
    // extra and round the address up into it.
    const VkDeviceSize scratchAlignment = InRT.ASProperties.minAccelerationStructureScratchOffsetAlignment;
    Buffer             scratch(
        sizes.buildScratchSize + scratchAlignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    OutScratchSize = sizes.buildScratchSize;

    buildInfo.dstAccelerationStructure  = accelerationStructure->GetHandle();
    buildInfo.scratchData.deviceAddress = AlignUp(scratch.GetDeviceAddress(), scratchAlignment);

    // ── 5. Record, submit, wait ──
    // Builds are GPU work, on a queue that supports compute (graphics queues do; transfer-only queues don't).
    // vkCmdBuildAccelerationStructuresKHR can build several structures at once, so it takes an array of build
    // infos and, for each, a pointer to its array of ranges. We build one, so: one info, one range pointer.
    VulkanContext&   context = EngineInternal::GetContext();
    VkCommandPool    pool    = VK_NULL_HANDLE;
    VkCommandBuffer  cmd     = VK_NULL_HANDLE;
    CommandBuffer::CreateCommandBufferPool(context._QueueFamilies.GraphicsFamily, pool);
    CommandBuffer::CreateCommandBuffer(cmd, pool);
    CommandBuffer::BeginRecording(cmd);

    const VkAccelerationStructureBuildRangeInfoKHR* ranges = InRanges.data();
    InRT.Fn.vkCmdBuildAccelerationStructuresKHR(cmd, 1, &buildInfo, &ranges);

    CommandBuffer::EndRecording(cmd);
    CommandBuffer::Submit(cmd, context.GetDevice()->GetGraphicsQueue());
    CommandBuffer::FreeCommandBuffer(cmd, pool, context.GetDevice()->GetGraphicsQueue()); // waits for the queue to go idle
    CommandBuffer::DestroyCommandPool(pool);

    // Waiting here is what lets the frame use the result without a barrier, and lets the scratch buffer (and
    // the TLAS instance buffer) be freed as soon as we return. If builds ever move into the frame's command
    // buffer, they need barriers instead:
    //   BLAS build -> TLAS build reading it:  ACCELERATION_STRUCTURE_BUILD / ACCELERATION_STRUCTURE_WRITE
    //                                          -> ACCELERATION_STRUCTURE_BUILD / ACCELERATION_STRUCTURE_READ
    //   TLAS build -> rays traced against it: ACCELERATION_STRUCTURE_BUILD / ACCELERATION_STRUCTURE_WRITE
    //                                          -> RAY_TRACING_SHADER / ACCELERATION_STRUCTURE_READ
    return accelerationStructure;
}
} // namespace

// ── AccelerationStructure ──────────────────────────────────────────────────────────────────────────

AccelerationStructure::AccelerationStructure(const RayTracingContext& InRT, VkAccelerationStructureTypeKHR InType, VkDeviceSize InSize)
    : _RT(InRT), _Size(InSize)
{
    _Storage = make_u<Buffer>(
        InSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkAccelerationStructureCreateInfoKHR createInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
    createInfo.buffer = _Storage->GetVKBuffer();
    createInfo.offset = 0; // must be a multiple of 256
    createInfo.size   = InSize;
    createInfo.type   = InType;
    ENSURE(_RT.Fn.vkCreateAccelerationStructureKHR(_RT.Device, &createInfo, nullptr, &_Handle) == VK_SUCCESS, "Failed to create acceleration structure.");

    VkAccelerationStructureDeviceAddressInfoKHR addressInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
    addressInfo.accelerationStructure = _Handle;
    _DeviceAddress                    = _RT.Fn.vkGetAccelerationStructureDeviceAddressKHR(_RT.Device, &addressInfo);
}

AccelerationStructure::~AccelerationStructure()
{
    // Caller guarantees the GPU is done with it. The storage buffer is released after this, by its Unique.
    _RT.Fn.vkDestroyAccelerationStructureKHR(_RT.Device, _Handle, nullptr);
}

// ── BLAS ───────────────────────────────────────────────────────────────────────────────────────────

Unique<AccelerationStructure> BuildBottomLevel(
    const RayTracingContext& InRT, const Model& InModel, const std::string& InDebugName, std::vector<GeometryRecord>& OutRecords)
{
    const std::vector<Mesh*>& meshes = InModel.GetMeshes();
    const uint32_t            stride = InModel.GetVertexStride();
    const VertexLayout&       layout = InModel.GetVertexLayout();

    ENSURE(InModel.GetIBO() != nullptr, "A BLAS needs indexed triangles; this model has no index buffer.");
    ENSURE(meshes.size() <= InRT.ASProperties.maxGeometryCount, "Model has more meshes than one BLAS can hold (maxGeometryCount).");
    ENSURE(layout.PositionOffset == 0, "Vertices must start with a 3-float position.");

    // All meshes live in the model's one VBO and one IBO, so every geometry points at the same two base
    // addresses. Which part belongs to which mesh is said per geometry in its build range.
    const VkDeviceAddress vertexBase = InModel.GetVBO()->GetDeviceAddress();
    const VkDeviceAddress indexBase  = InModel.GetIBO()->GetDeviceAddress();

    std::vector<VkAccelerationStructureGeometryKHR>       geometries;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    geometries.reserve(meshes.size());
    ranges.reserve(meshes.size());

    uint32_t firstVertex      = 0; // this mesh's first vertex, counted from the start of the VBO
    uint32_t indexOffsetBytes = 0; // this mesh's first index, in bytes from the start of the IBO
    uint64_t triangleCount    = 0;
    uint32_t alphaTestedCount = 0;

    for (const Mesh* mesh : meshes)
    {
        const uint32_t        vertexCount = static_cast<uint32_t>(mesh->GetVertexCount());
        const uint32_t        indexCount  = static_cast<uint32_t>(mesh->GetIndexCount());
        const MaterialParams& material    = mesh->GetMaterialParams();
        const bool            opaque      = material.Alpha == MaterialParams::AlphaMode::Opaque;

        VkAccelerationStructureGeometryKHR geometry{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
        geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        // OPAQUE: never run any-hit shaders for these triangles, which lets the hardware skip them. Alpha-tested
        // materials (Sponza's leaves and chains) leave it off, so the any-hit shader gets to reject the
        // transparent parts of their triangles.
        geometry.flags = opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;

        VkAccelerationStructureGeometryTrianglesDataKHR& triangles = geometry.geometry.triangles;
        triangles.sType                    = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        triangles.vertexFormat             = VK_FORMAT_R32G32B32_SFLOAT; // position: the first attribute of every vertex
        triangles.vertexData.deviceAddress = vertexBase;                 // whole-model base; firstVertex picks this mesh
        triangles.vertexStride             = stride;                     // steps over uv/normal/tangent/bitangent to the next position
        // Highest vertex index this geometry can reach, counted from vertexData (firstVertex included).
        triangles.maxVertex               = firstVertex + (vertexCount > 0 ? vertexCount - 1 : 0);
        triangles.indexType               = VK_INDEX_TYPE_UINT32;
        triangles.indexData.deviceAddress = indexBase; // whole-model base; primitiveOffset picks this mesh
        triangles.transformData           = {};        // no per-mesh transform: the TLAS instance places the whole model

        VkAccelerationStructureBuildRangeInfoKHR range{};
        range.primitiveCount  = indexCount / 3;   // triangles
        range.primitiveOffset = indexOffsetBytes; // where this mesh's indices start in indexData
        range.firstVertex     = firstVertex;      // added to every index: indices count from 0 within each mesh, so this
                                                  // does what DrawIndexed's per-mesh vertex-buffer bind offset does
        range.transformOffset = 0;

        geometries.push_back(geometry);
        ranges.push_back(range);

        // Same mesh, as the hit shader will see it: addresses pre-offset to this mesh, so its local indices
        // can be used directly.
        OutRecords.push_back(GeometryRecord{
            .VertexAddress            = vertexBase + static_cast<VkDeviceAddress>(firstVertex) * stride,
            .IndexAddress             = indexBase + indexOffsetBytes,
            .VertexStrideFloats       = layout.StrideFloats,
            .UVOffset                 = layout.UVOffset,
            .NormalOffset             = layout.NormalOffset,
            .AlphaMode                = static_cast<uint32_t>(material.Alpha),
            .BaseColorFactor          = material.BaseColorFactor,
            .EmissiveFactor           = glm::vec4(material.EmissiveFactor, 0.0f),
            .BaseColorTexture         = 0,
            .NormalTexture            = 0,
            .MetallicRoughnessTexture = 0,
            .MetallicFactor           = material.MetallicFactor,
            .RoughnessFactor          = material.RoughnessFactor,
            .AlphaCutoff              = material.AlphaCutoff,
            .Padding                  = {},
        });

        firstVertex += vertexCount;
        indexOffsetBytes += indexCount * static_cast<uint32_t>(sizeof(uint32_t));
        triangleCount += range.primitiveCount;
        alphaTestedCount += opaque ? 0 : 1;
    }

    VkDeviceSize scratchSize = 0;
    auto         blas        = BuildAndWait(InRT, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, geometries, ranges, scratchSize);

    PrintInfo(
        "BLAS '" + InDebugName + "': " + std::to_string(geometries.size()) + " geometries (" + std::to_string(alphaTestedCount) + " alpha-tested), " +
        std::to_string(triangleCount) + " triangles, " +
        Megabytes(blas->GetSize()) + " (build scratch " + Megabytes(scratchSize) + ")");
    return blas;
}

// ── TLAS ───────────────────────────────────────────────────────────────────────────────────────────

Unique<AccelerationStructure> BuildTopLevel(const RayTracingContext& InRT, const std::vector<VkAccelerationStructureInstanceKHR>& InInstances)
{
    ENSURE(!InInstances.empty(), "The path tracer scene has no mesh objects to build a TLAS from.");
    ENSURE(InInstances.size() <= InRT.ASProperties.maxInstanceCount, "More instances than one TLAS can hold (maxInstanceCount).");

    // The instance list is build *input*, read from GPU memory just like vertices are for a BLAS.
    const VkDeviceSize instanceBytes = sizeof(VkAccelerationStructureInstanceKHR) * InInstances.size();
    Buffer             instanceBuffer(
        instanceBytes,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        InInstances.data());
    ENSURE(instanceBuffer.GetDeviceAddress() % 16 == 0, "TLAS instance data must be 16-byte aligned.");

    VkAccelerationStructureGeometryKHR geometry{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
    geometry.geometryType                       = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances.sType           = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    geometry.geometry.instances.arrayOfPointers = VK_FALSE; // a packed array of instances, not an array of pointers to them
    geometry.geometry.instances.data.deviceAddress = instanceBuffer.GetDeviceAddress();

    VkAccelerationStructureBuildRangeInfoKHR range{};
    range.primitiveCount = static_cast<uint32_t>(InInstances.size()); // for a TLAS, "primitives" are instances

    VkDeviceSize scratchSize = 0;
    auto         tlas        = BuildAndWait(InRT, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, { geometry }, { range }, scratchSize);

    PrintInfo("TLAS: " + std::to_string(InInstances.size()) + " instances, " + Megabytes(tlas->GetSize()) + " (build scratch " + Megabytes(scratchSize) + ")");
    return tlas; // instanceBuffer can go now: the build has finished reading it
}
