#include "FrameUniforms.h"

#include "Device.h"
#include "PhysicalDevice.h"
#include "Utils.h"
#include "VulkanContext.h"

FrameUniformBuffer::FrameUniformBuffer(VulkanContext& InContext, VkDeviceSize InDataSize) : _Context(InContext), _DataSize(InDataSize)
{
    // The alignment is a power of two (the spec guarantees it), so rounding up is a mask.
    const VkDeviceSize alignment = _Context.GetPhysicalDevice()->GetVKProperties().limits.minUniformBufferOffsetAlignment;
    _SliceSize                   = (_DataSize + alignment - 1) & ~(alignment - 1);

    Utils::CreateVKBuffer(
        _SliceSize * MAX_FRAMES_IN_FLIGHT,
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        _Buffer,
        _Memory);

    void* mapped = nullptr;
    vkMapMemory(_Context.GetDevice()->GetVKDevice(), _Memory, 0, VK_WHOLE_SIZE, 0, &mapped);
    _Mapped = static_cast<std::byte*>(mapped);
}

FrameUniformBuffer::~FrameUniformBuffer()
{
    VkDevice device = _Context.GetDevice()->GetVKDevice();
    vkUnmapMemory(device, _Memory);
    vkDestroyBuffer(device, _Buffer, nullptr);
    vkFreeMemory(device, _Memory, nullptr);
}

void FrameUniformBuffer::Upload(uint32_t InFrame, const void* InData)
{
    ENSURE(InFrame < MAX_FRAMES_IN_FLIGHT, "FrameUniformBuffer::Upload: frame index out of range.");
    memcpy(_Mapped + GetDynamicOffset(InFrame), InData, static_cast<size_t>(_DataSize));
}

uint32_t FrameUniformBuffer::GetDynamicOffset(uint32_t InFrame) const
{
    return static_cast<uint32_t>(_SliceSize * InFrame);
}

VkBuffer FrameUniformBuffer::GetVKBuffer() const
{
    return _Buffer;
}

VkDeviceSize FrameUniformBuffer::GetDataSize() const
{
    return _DataSize;
}
