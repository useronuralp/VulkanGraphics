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
// Shader group indices. The pipeline's groups, the handles we fetch for them and the SBT regions all use
// this order.
enum ShaderGroup : uint32_t
{
    kRaygenGroup = 0,
    kMissGroup,
    kHitGroup,
    kGroupCount
};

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
} // namespace

RayTracingPipeline::RayTracingPipeline(VulkanContext& InContext, const RayTracingContext& InRT, const RayTracingPipelineDesc& InDesc)
    : _RT(InRT), _Device(InContext.GetDevice()->GetVKDevice()), _PushConstantSize(InDesc.PushConstantSize), _PushConstantStages(InDesc.PushConstantStages)
{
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

    // ── Stages: one per shader. Groups below refer to them by index into this array ──
    VkShaderModule modules[kGroupCount] = {
        CreateShaderModule(_Device, InDesc.RaygenShaderPath),
        CreateShaderModule(_Device, InDesc.MissShaderPath),
        CreateShaderModule(_Device, InDesc.ClosestHitShaderPath),
    };
    const VkShaderStageFlagBits stageBits[kGroupCount] = { VK_SHADER_STAGE_RAYGEN_BIT_KHR, VK_SHADER_STAGE_MISS_BIT_KHR, VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR };

    VkPipelineShaderStageCreateInfo stages[kGroupCount]{};
    for (uint32_t i = 0; i < kGroupCount; i++)
    {
        stages[i]        = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        stages[i].stage  = stageBits[i];
        stages[i].module = modules[i];
        stages[i].pName  = "main";
    }

    // ── Groups: what the SBT will hold a handle for ──
    //   GENERAL group:       exactly one raygen, miss or callable shader (generalShader)
    //   TRIANGLES hit group: what runs when a ray hits a triangle. closestHit (nearest hit only), anyHit (every
    //                        candidate hit, e.g. for alpha testing), intersection must stay unused for triangles.
    // Every field that doesn't apply must be VK_SHADER_UNUSED_KHR.
    VkRayTracingShaderGroupCreateInfoKHR groups[kGroupCount]{};
    for (auto& group : groups)
    {
        group                    = { VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR };
        group.generalShader      = VK_SHADER_UNUSED_KHR;
        group.closestHitShader   = VK_SHADER_UNUSED_KHR;
        group.anyHitShader       = VK_SHADER_UNUSED_KHR;
        group.intersectionShader = VK_SHADER_UNUSED_KHR;
    }
    groups[kRaygenGroup].type          = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
    groups[kRaygenGroup].generalShader = kRaygenGroup;
    groups[kMissGroup].type            = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
    groups[kMissGroup].generalShader   = kMissGroup;
    groups[kHitGroup].type             = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
    groups[kHitGroup].closestHitShader = kHitGroup;

    // Recursion depth 1: only raygen calls traceRayEXT. Hit/miss shaders just report back, and any bouncing
    // happens as a loop in raygen, so we never depend on the GPU's recursion limit (the spec only guarantees 1).
    ENSURE(_RT.PipelineProperties.maxRayRecursionDepth >= 1, "GPU reports a ray recursion depth of 0.");

    VkRayTracingPipelineCreateInfoKHR pipelineInfo{ VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR };
    pipelineInfo.stageCount                   = kGroupCount;
    pipelineInfo.pStages                      = stages;
    pipelineInfo.groupCount                   = kGroupCount;
    pipelineInfo.pGroups                      = groups;
    pipelineInfo.maxPipelineRayRecursionDepth = 1;
    pipelineInfo.layout                       = _Layout;
    ENSURE(
        _RT.Fn.vkCreateRayTracingPipelinesKHR(_Device, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &_Pipeline) == VK_SUCCESS,
        "Failed to create ray tracing pipeline.");

    for (VkShaderModule shaderModule : modules)
    {
        vkDestroyShaderModule(_Device, shaderModule, nullptr); // the pipeline holds its own compiled copy
    }

    CreateShaderBindingTable();
}

RayTracingPipeline::~RayTracingPipeline()
{
    // Caller guarantees the GPU is done with it.
    vkDestroyPipeline(_Device, _Pipeline, nullptr);
    vkDestroyPipelineLayout(_Device, _Layout, nullptr);
}

void RayTracingPipeline::CreateShaderBindingTable()
{
    // A group *handle* is an opaque blob (shaderGroupHandleSize bytes) the driver uses to identify the group's
    // shaders. The SBT is just those handles copied into a GPU buffer, laid out in regions the GPU indexes:
    //
    //   base ─┬─ raygen region: 1 record     (region size must equal its stride)
    //         ├─ miss region:   1 record     (missIndex in traceRayEXT picks the record)
    //         └─ hit region:    1 record     (instance SBT offset + sbtRecordOffset + geometryIndex * sbtRecordStride)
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

    // Each region's size is rounded up to the base alignment, so the next region starts aligned too.
    _RaygenRegion.stride = AlignUp(recordStride, baseAlignment); // raygen: size must equal stride
    _RaygenRegion.size   = _RaygenRegion.stride;
    _MissRegion.stride   = recordStride;
    _MissRegion.size     = AlignUp(1 * recordStride, baseAlignment);
    _HitRegion.stride    = recordStride;
    _HitRegion.size      = AlignUp(1 * recordStride, baseAlignment);

    // The handles, tightly packed in group order: handleSize bytes each.
    std::vector<uint8_t> handles(kGroupCount * handleSize);
    ENSURE(
        _RT.Fn.vkGetRayTracingShaderGroupHandlesKHR(_Device, _Pipeline, 0, kGroupCount, handles.size(), handles.data()) == VK_SUCCESS,
        "Failed to get ray tracing shader group handles.");

    // Lay the table out on the CPU, then copy it into the buffer.
    const VkDeviceSize   tableSize = _RaygenRegion.size + _MissRegion.size + _HitRegion.size;
    std::vector<uint8_t> table(tableSize, 0);
    std::memcpy(table.data(), handles.data() + kRaygenGroup * handleSize, handleSize);
    std::memcpy(table.data() + _RaygenRegion.size, handles.data() + kMissGroup * handleSize, handleSize);
    std::memcpy(table.data() + _RaygenRegion.size + _MissRegion.size, handles.data() + kHitGroup * handleSize, handleSize);

    // Region addresses must be base-aligned, and a buffer's own address isn't guaranteed to be: allocate one
    // alignment's worth extra and start the table at the first aligned address inside it.
    // Host-visible: it's written once from the CPU and is tiny; the GPU reads a handle per raygen/miss/hit.
    _SBT = make_u<Buffer>(
        tableSize + baseAlignment,
        VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    const VkDeviceAddress tableAddress = AlignUp(_SBT->GetDeviceAddress(), baseAlignment);
    _SBT->Write(table.data(), tableSize, tableAddress - _SBT->GetDeviceAddress());

    _RaygenRegion.deviceAddress = tableAddress;
    _MissRegion.deviceAddress   = tableAddress + _RaygenRegion.size;
    _HitRegion.deviceAddress    = tableAddress + _RaygenRegion.size + _MissRegion.size;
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
