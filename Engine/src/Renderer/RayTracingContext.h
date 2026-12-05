#pragma once
#include "RayTracingFunctions.h"

#include <vulkan/vulkan.h>

// -------------------------------------------------------------------------------------------------
// RayTracingContext
// -------------------------------------------------------------------------------------------------
// Everything the RT helpers (acceleration-structure builds, the RT pipeline and its SBT) need from the device,
// in one object: the extension entry points, plus the hardware limits that size and align what they create.
//
// Same ownership rule as RayTracingFunctions: VulkanPathTracer owns the only instance and hands it down by
// const&, so the dependency shows in signatures and nothing outside the path tracer can reach it.
// -------------------------------------------------------------------------------------------------
struct RayTracingContext
{
    VkDevice            Device = VK_NULL_HANDLE;
    RayTracingFunctions Fn;

    // Properties are fixed numbers describing the hardware (read-only, unlike features, which you enable).
    //   PipelineProperties: SBT handle size and alignments, max recursion depth, max rays per dispatch
    //   ASProperties:       scratch-address alignment, max geometries per BLAS, max instances per TLAS
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR    PipelineProperties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR };
    VkPhysicalDeviceAccelerationStructurePropertiesKHR ASProperties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };

    // The device must have been created with the RT extensions enabled (see ResolveDeviceRequirementsFor).
    void Init(VkDevice InDevice, VkPhysicalDevice InPhysicalDevice)
    {
        Device = InDevice;
        Fn.Load(InDevice);

        // Same pNext-chain pattern as features: the driver fills in every struct in the chain it recognises.
        VkPhysicalDeviceProperties2 properties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
        properties.pNext         = &PipelineProperties;
        PipelineProperties.pNext = &ASProperties;
        ASProperties.pNext       = nullptr;
        vkGetPhysicalDeviceProperties2(InPhysicalDevice, &properties);

        // Unlink: the two members shouldn't keep chaining to each other after the query.
        PipelineProperties.pNext = nullptr;
    }
};

// Rounds InValue up to the next multiple of InAlignment. Vulkan RT is full of "this address/size must be a
// multiple of N" rules (scratch memory, SBT regions), and N comes from the properties above.
inline VkDeviceSize AlignUp(VkDeviceSize InValue, VkDeviceSize InAlignment)
{
    return (InValue + InAlignment - 1) / InAlignment * InAlignment;
}
