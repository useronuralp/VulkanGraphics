#pragma once
#include "core.h"

#include <cstddef>
#include <vulkan/vulkan.h>

class VulkanContext;

// Must match the shaders: MAX_POINT_LIGHT (the size of the point light arrays in the uniform block) and the size of
// PBRShader.frag's u_PointShadowMap array.
inline constexpr uint32_t kMaxPointLights         = 10;
inline constexpr uint32_t kMaxShadowedPointLights = 5;

// -------------------------------------------------------------------------------------------------
// GlobalUniforms
// -------------------------------------------------------------------------------------------------
// The uniform block every raster pass reads (binding 0 of their descriptor sets). Each shader declares the part of it
// that it uses, always starting from the top, so a descriptor's range is the size of that prefix. Every member is a vec4
// or mat4 (or an array of them), so the C++ layout matches std140 with no padding.
// -------------------------------------------------------------------------------------------------
struct GlobalUniforms
{
    glm::mat4 viewMatrix;
    glm::mat4 projMatrix;
    // ^ emissiveShader.vert and cubemap.vert read up to here (kViewProjectionUniformsSize).
    glm::mat4 directionalLightMVP;
    glm::vec4 dirLightPos;
    glm::vec4 cameraPosition;
    glm::vec4 viewportDimension;
    // ^ particle.vert reads up to here (kParticleUniformsSize). PBR and the shadow passes read the whole block.
    glm::vec4 pointLightPositions[kMaxPointLights];
    glm::vec4 pointLightIntensities[kMaxPointLights];
    glm::vec4 pointLightColors[kMaxPointLights];
    glm::vec4 enablePointLightShadows;
    glm::vec4 directionalLightIntensity;
    glm::mat4 shadowMatrices[kMaxPointLights][6];
    glm::vec4 pointFarPlane;
    glm::vec4 pointLightCount;
};
static_assert(sizeof(GlobalUniforms) == 4624, "Must match the globalUBO block in PBRShader.frag.");

// Descriptor ranges for the shaders that only declare the start of the block.
inline constexpr VkDeviceSize kViewProjectionUniformsSize = offsetof(GlobalUniforms, directionalLightMVP);
inline constexpr VkDeviceSize kParticleUniformsSize       = offsetof(GlobalUniforms, pointLightPositions);

// -------------------------------------------------------------------------------------------------
// FrameUniformBuffer
// -------------------------------------------------------------------------------------------------
// Where GlobalUniforms lives on the GPU. The CPU rewrites the block every frame while the GPU may still be drawing up
// to MAX_FRAMES_IN_FLIGHT - 1 earlier frames that read it. So the buffer holds one copy (a slice) per frame in flight,
// and frame N only writes slice N: BeginFrame's fence wait guarantees the GPU is done with it by then.
//
// The descriptors pointing at it are dynamic uniform buffers (VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC): written once,
// relative to slice 0, and every vkCmdBindDescriptorSets adds the slice's start (GetDynamicOffset) to them.
// -------------------------------------------------------------------------------------------------
class FrameUniformBuffer
{
   public:
    FrameUniformBuffer(VulkanContext& InContext, VkDeviceSize InDataSize);
    ~FrameUniformBuffer();

    FrameUniformBuffer(const FrameUniformBuffer&)            = delete;
    FrameUniformBuffer& operator=(const FrameUniformBuffer&) = delete;

    // Copies GetDataSize() bytes into frame InFrame's slice. Only for the frame being recorded (see above).
    void Upload(uint32_t InFrame, const void* InData);

    // For vkCmdBindDescriptorSets' pDynamicOffsets: where frame InFrame's slice starts.
    uint32_t     GetDynamicOffset(uint32_t InFrame) const;
    VkBuffer     GetVKBuffer() const;
    VkDeviceSize GetDataSize() const;

   private:
    VulkanContext& _Context;
    VkDeviceSize   _DataSize  = 0;
    VkDeviceSize   _SliceSize = 0; // _DataSize rounded up: slices must start at multiples of minUniformBufferOffsetAlignment
    VkBuffer       _Buffer    = VK_NULL_HANDLE;
    VkDeviceMemory _Memory    = VK_NULL_HANDLE;
    std::byte*     _Mapped    = nullptr; // mapped for the buffer's whole life; host-coherent, so no flushes needed
};
