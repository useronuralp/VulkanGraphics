#pragma once
#include "core.h"

#include <type_traits>
#include <vulkan/vulkan.h>

class Buffer;
class DescriptorSetLayout;
class VulkanContext;
struct RayTracingContext;

// What the ray-tracing pipeline is made of. Designated-initialiser friendly, like ComputePipelineDesc.
struct RayTracingPipelineDesc
{
    std::string              RaygenShaderPath;     // relative to Engine/
    std::vector<std::string> MissShaderPaths;      // miss record i = the missIndex argument of traceRayEXT
    std::string              ClosestHitShaderPath; // relative to Engine/
    std::string              AnyHitShaderPath;     // optional ("" = none). Runs for candidate hits on non-opaque geometry.
    std::vector<Ref<DescriptorSetLayout>> SetLayouts; // set = 0, 1, ... in declaration order
    uint32_t                              PushConstantSize   = 0;
    VkShaderStageFlags                    PushConstantStages = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
};

// -------------------------------------------------------------------------------------------------
// RayTracingPipeline
// -------------------------------------------------------------------------------------------------
// A ray-tracing pipeline is a set of shaders, grouped:
//   raygen    (general group)      runs once per pixel; builds the camera ray and calls traceRayEXT
//   miss      (general group each) runs when a ray hits nothing; traceRayEXT's missIndex picks which one
//   hit group (triangles)          closest hit: runs once for the nearest accepted hit
//                                  any hit (optional): runs for every candidate hit on non-opaque geometry
//                                  and may reject it (alpha testing)
// Unlike a graphics pipeline, which shader runs isn't fixed when you bind it: the GPU picks per ray, by
// looking up the group's *handle* in the shader binding table (SBT), a buffer the app lays out itself.
// This class creates both and records the per-frame calls.
// -------------------------------------------------------------------------------------------------
class RayTracingPipeline
{
   public:
    RayTracingPipeline(VulkanContext& InContext, const RayTracingContext& InRT, const RayTracingPipelineDesc& InDesc);
    ~RayTracingPipeline();

    RayTracingPipeline(const RayTracingPipeline&)            = delete;
    RayTracingPipeline& operator=(const RayTracingPipeline&) = delete;

    void Bind(VkCommandBuffer InCmd) const;
    void BindDescriptorSet(VkCommandBuffer InCmd, VkDescriptorSet InSet, uint32_t InSetIndex = 0) const;

    template <typename T>
    void PushConstants(VkCommandBuffer InCmd, const T& InData) const
    {
        static_assert(std::is_trivially_copyable_v<T>, "Push constants are copied byte for byte.");
        PushConstants(InCmd, &InData, sizeof(T));
    }
    void PushConstants(VkCommandBuffer InCmd, const void* InData, uint32_t InSize) const;

    // Launches one raygen invocation per pixel of a InWidth x InHeight grid.
    void TraceRays(VkCommandBuffer InCmd, uint32_t InWidth, uint32_t InHeight) const;

   private:
    void CreateShaderBindingTable(uint32_t InMissCount);

    const RayTracingContext& _RT;
    VkDevice                 _Device             = VK_NULL_HANDLE;
    VkPipelineLayout         _Layout             = VK_NULL_HANDLE;
    VkPipeline               _Pipeline           = VK_NULL_HANDLE;
    uint32_t                 _PushConstantSize   = 0;
    VkShaderStageFlags       _PushConstantStages = 0;

    // The SBT and the four regions of it that vkCmdTraceRaysKHR is given (address, stride, size each).
    Unique<Buffer>                  _SBT;
    VkStridedDeviceAddressRegionKHR _RaygenRegion{};
    VkStridedDeviceAddressRegionKHR _MissRegion{};
    VkStridedDeviceAddressRegionKHR _HitRegion{};
    VkStridedDeviceAddressRegionKHR _CallableRegion{}; // unused: stays all zero
};
