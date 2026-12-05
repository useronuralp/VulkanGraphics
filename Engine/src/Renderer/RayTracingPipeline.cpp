#include "RayTracingPipeline.h"

#include "Buffer.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "RayTracingContext.h"
#include "Utils.h"
#include "VulkanContext.h"

#include <cstring>

namespace
{
VkShaderModule CreateShaderModule(VkDevice InDevice, const std::string& InPath)
{
    const std::vector<char> code = Utils::ReadFile(InPath);

    VkShaderModuleCreateInfo moduleInfo{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    moduleInfo.codeSize = code.size();
    moduleInfo.pCode    = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule shaderModule = VK_NULL_HANDLE;
    ENSURE(vkCreateShaderModule(InDevice, &moduleInfo, nullptr, &shaderModule) == VK_SUCCESS, "Failed to create shader module for " + InPath);
    return shaderModule;
}

VkRayTracingShaderGroupCreateInfoKHR EmptyGroup(VkRayTracingShaderGroupTypeKHR InType)
{
    // Every shader slot that doesn't apply to a group must be VK_SHADER_UNUSED_KHR.
    VkRayTracingShaderGroupCreateInfoKHR group{ VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR };
    group.type               = InType;
    group.generalShader      = VK_SHADER_UNUSED_KHR;
    group.closestHitShader   = VK_SHADER_UNUSED_KHR;
    group.anyHitShader       = VK_SHADER_UNUSED_KHR;
    group.intersectionShader = VK_SHADER_UNUSED_KHR;
    return group;
}
} // namespace

RayTracingPipeline::RayTracingPipeline(VulkanContext& InContext, const RayTracingContext& InRT, const RayTracingPipelineDesc& InDesc)
    : _RT(InRT), _Device(InContext.GetDevice()->GetVKDevice()), _PushConstantSize(InDesc.PushConstantSize), _PushConstantStages(InDesc.PushConstantStages)
{
    ENSURE(!InDesc.MissShaderPaths.empty(), "A ray tracing pipeline needs at least one miss shader.");

    // ── Layout: same idea as for graphics and compute pipelines ──
    std::vector<VkDescriptorSetLayout> setLayouts;
    setLayouts.reserve(InDesc.SetLayouts.size());
    for (const auto& layout : InDesc.SetLayouts)
    {
        setLayouts.push_back(layout->GetDescriptorLayout());
    }

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = _PushConstantStages;
    pushRange.offset     = 0;
    pushRange.size       = _PushConstantSize;

    VkPipelineLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    layoutInfo.setLayoutCount         = static_cast<uint32_t>(setLayouts.size());
    layoutInfo.pSetLayouts            = setLayouts.data();
    layoutInfo.pushConstantRangeCount = _PushConstantSize > 0 ? 1u : 0u;
    layoutInfo.pPushConstantRanges    = _PushConstantSize > 0 ? &pushRange : nullptr;
    ENSURE(vkCreatePipelineLayout(_Device, &layoutInfo, nullptr, &_Layout) == VK_SUCCESS, "Failed to create ray tracing pipeline layout.");

    // ── Stages: one per shader. Groups refer to them by index into this array ──
    //   [0] raygen, [1 .. missCount] miss shaders, then closest hit, then (optionally) any hit
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    auto addStage = [&](VkShaderStageFlagBits InStage, const std::string& InPath)
    {
        VkPipelineShaderStageCreateInfo stage{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        stage.stage  = InStage;
        stage.module = CreateShaderModule(_Device, InPath);
        stage.pName  = "main";
        stages.push_back(stage);
        return static_cast<uint32_t>(stages.size() - 1);
    };

    // ── Groups: what the SBT holds a handle for, in this order: raygen, each miss, the hit group ──
    //   GENERAL group:       exactly one raygen, miss or callable shader (generalShader)
    //   TRIANGLES hit group: closestHit (nearest accepted hit) and/or anyHit (every candidate on non-opaque
    //                        geometry); intersection must stay unused for triangles.
    std::vector<VkRayTracingShaderGroupCreateInfoKHR> groups;

    auto raygenGroup          = EmptyGroup(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
    raygenGroup.generalShader = addStage(VK_SHADER_STAGE_RAYGEN_BIT_KHR, InDesc.RaygenShaderPath);
    groups.push_back(raygenGroup);

    for (const std::string& missPath : InDesc.MissShaderPaths)
    {
        auto missGroup          = EmptyGroup(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
        missGroup.generalShader = addStage(VK_SHADER_STAGE_MISS_BIT_KHR, missPath);
        groups.push_back(missGroup);
    }

    auto hitGroup             = EmptyGroup(VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR);
    hitGroup.closestHitShader = addStage(VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, InDesc.ClosestHitShaderPath);
    if (!InDesc.AnyHitShaderPath.empty())
    {
        hitGroup.anyHitShader = addStage(VK_SHADER_STAGE_ANY_HIT_BIT_KHR, InDesc.AnyHitShaderPath);
    }
    groups.push_back(hitGroup);

    // Recursion depth 1: only raygen calls traceRayEXT. Hit/miss shaders just report back, and bouncing happens
    // as a loop in raygen, so we never depend on the GPU's recursion limit (the spec only guarantees 1).
    ENSURE(_RT.PipelineProperties.maxRayRecursionDepth >= 1, "GPU reports a ray recursion depth of 0.");

    VkRayTracingPipelineCreateInfoKHR pipelineInfo{ VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR };
    pipelineInfo.stageCount                   = static_cast<uint32_t>(stages.size());
    pipelineInfo.pStages                      = stages.data();
    pipelineInfo.groupCount                   = static_cast<uint32_t>(groups.size());
    pipelineInfo.pGroups                      = groups.data();
    pipelineInfo.maxPipelineRayRecursionDepth = 1;
    pipelineInfo.layout                       = _Layout;
    ENSURE(
        _RT.Fn.vkCreateRayTracingPipelinesKHR(_Device, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &_Pipeline) == VK_SUCCESS,
        "Failed to create ray tracing pipeline.");

    for (const auto& stage : stages)
    {
        vkDestroyShaderModule(_Device, stage.module, nullptr); // the pipeline holds its own compiled copy
    }

    CreateShaderBindingTable(static_cast<uint32_t>(InDesc.MissShaderPaths.size()));
}

RayTracingPipeline::~RayTracingPipeline()
{
    // Caller guarantees the GPU is done with it.
    vkDestroyPipeline(_Device, _Pipeline, nullptr);
    vkDestroyPipelineLayout(_Device, _Layout, nullptr);
}

void RayTracingPipeline::CreateShaderBindingTable(uint32_t InMissCount)
{
    // A group *handle* is an opaque blob (shaderGroupHandleSize bytes) the driver uses to identify the group's
    // shaders. The SBT is just those handles copied into a GPU buffer, laid out in regions the GPU indexes:
    //
    //   base ─┬─ raygen region: 1 record            (region size must equal its stride)
    //         ├─ miss region:   InMissCount records (traceRayEXT's missIndex picks one)
    //         └─ hit region:    1 record            (instance SBT offset + sbtRecordOffset + geometryIndex * sbtRecordStride)
    //
    // Alignment rules, all from the properties (values on an RTX 4090 in brackets):
    //   shaderGroupHandleSize      [32] bytes per handle
    //   shaderGroupHandleAlignment [32] each record's start, i.e. the stride, is a multiple of this
    //   shaderGroupBaseAlignment   [64] each region's start address is a multiple of this
    // Records could carry extra per-record data after the handle; ours are just the handle.
    const auto&        props         = _RT.PipelineProperties;
    const uint32_t     handleSize    = props.shaderGroupHandleSize;
    const VkDeviceSize recordStride  = AlignUp(handleSize, props.shaderGroupHandleAlignment);
    const VkDeviceSize baseAlignment = props.shaderGroupBaseAlignment;
    const uint32_t     groupCount    = 1 + InMissCount + 1; // raygen, misses, hit group (same order as the groups)

    // Each region's size is rounded up to the base alignment, so the next region starts aligned too.
    _RaygenRegion.stride = AlignUp(recordStride, baseAlignment); // raygen: size must equal stride
    _RaygenRegion.size   = _RaygenRegion.stride;
    _MissRegion.stride   = recordStride;
    _MissRegion.size     = AlignUp(InMissCount * recordStride, baseAlignment);
    _HitRegion.stride    = recordStride;
    _HitRegion.size      = AlignUp(1 * recordStride, baseAlignment);

    // The handles, tightly packed in group order: handleSize bytes each.
    std::vector<uint8_t> handles(groupCount * handleSize);
    ENSURE(
        _RT.Fn.vkGetRayTracingShaderGroupHandlesKHR(_Device, _Pipeline, 0, groupCount, handles.size(), handles.data()) == VK_SUCCESS,
        "Failed to get ray tracing shader group handles.");
    auto handle = [&](uint32_t InGroup) { return handles.data() + InGroup * handleSize; };

    // Lay the table out on the CPU, then copy it into the buffer.
    const VkDeviceSize   missStart = _RaygenRegion.size;
    const VkDeviceSize   hitStart  = _RaygenRegion.size + _MissRegion.size;
    const VkDeviceSize   tableSize = hitStart + _HitRegion.size;
    std::vector<uint8_t> table(tableSize, 0);

    std::memcpy(table.data(), handle(0), handleSize);
    for (uint32_t miss = 0; miss < InMissCount; miss++)
    {
        std::memcpy(table.data() + missStart + miss * recordStride, handle(1 + miss), handleSize);
    }
    std::memcpy(table.data() + hitStart, handle(1 + InMissCount), handleSize);

    // Region addresses must be base-aligned, and a buffer's own address isn't guaranteed to be: allocate one
    // alignment's worth extra and start the table at the first aligned address inside it.
    // Host-visible: it's written once from the CPU and is tiny.
    _SBT = make_u<Buffer>(
        tableSize + baseAlignment,
        VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    const VkDeviceAddress tableAddress = AlignUp(_SBT->GetDeviceAddress(), baseAlignment);
    _SBT->Write(table.data(), tableSize, tableAddress - _SBT->GetDeviceAddress());

    _RaygenRegion.deviceAddress = tableAddress;
    _MissRegion.deviceAddress   = tableAddress + missStart;
    _HitRegion.deviceAddress    = tableAddress + hitStart;
}

void RayTracingPipeline::Bind(VkCommandBuffer InCmd) const
{
    vkCmdBindPipeline(InCmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, _Pipeline);
}

void RayTracingPipeline::BindDescriptorSet(VkCommandBuffer InCmd, VkDescriptorSet InSet, uint32_t InSetIndex) const
{
    // Ray tracing has its own bind point, separate from graphics and compute.
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, _Layout, InSetIndex, 1, &InSet, 0, nullptr);
}

void RayTracingPipeline::PushConstants(VkCommandBuffer InCmd, const void* InData, uint32_t InSize) const
{
    ENSURE(InSize <= _PushConstantSize, "Push constant data is larger than the range declared for this pipeline.");
    vkCmdPushConstants(InCmd, _Layout, _PushConstantStages, 0, InSize, InData);
}

void RayTracingPipeline::TraceRays(VkCommandBuffer InCmd, uint32_t InWidth, uint32_t InHeight) const
{
    ENSURE(
        static_cast<uint64_t>(InWidth) * InHeight <= _RT.PipelineProperties.maxRayDispatchInvocationCount,
        "Ray dispatch larger than maxRayDispatchInvocationCount.");
    _RT.Fn.vkCmdTraceRaysKHR(InCmd, &_RaygenRegion, &_MissRegion, &_HitRegion, &_CallableRegion, InWidth, InHeight, 1);
}
