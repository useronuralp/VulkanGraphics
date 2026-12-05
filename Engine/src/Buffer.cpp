#include "Buffer.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Utils.h"
#include "VulkanContext.h"

namespace
{
// Extra usage for buffers that hold geometry. With ray tracing on, the path tracer builds acceleration
// structures straight from these buffers (no copies), which needs:
//   SHADER_DEVICE_ADDRESS                       the buffer gets a 64-bit GPU address. AS builds (and later the
//                                               hit shaders) take raw addresses rather than VkBuffer handles.
//   ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY permission for an AS build to read the buffer.
// Both are only legal when the device enabled bufferDeviceAddress and VK_KHR_acceleration_structure, which the
// rasterizer's device doesn't, so they're added only then. Contents and meaning are the same in both modes.
VkBufferUsageFlags GeometryBufferUsage()
{
    if (EngineInternal::GetContext().GetDevice()->IsRayTracingEnabled())
    {
        return VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    }
    return 0;
}

// The address never changes for the buffer's lifetime, so it's queried once at creation. 0 = no address
// (the buffer wasn't created with SHADER_DEVICE_ADDRESS; asking Vulkan for one would be invalid).
VkDeviceAddress QueryDeviceAddress(VkBuffer InBuffer, VkBufferUsageFlags InUsage)
{
    if (!(InUsage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT))
    {
        return 0;
    }

    VkBufferDeviceAddressInfo info{ VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO };
    info.buffer = InBuffer;
    return vkGetBufferDeviceAddress(EngineInternal::GetContext().GetDevice()->GetVKDevice(), &info);
}
} // namespace

VertexBuffer::VertexBuffer(const std::vector<float>& vertices) : m_Vertices(vertices)
{
    VkDeviceSize bufferSize = m_Vertices.size() * sizeof(float);
    // The buffer we create on host side.
    VkBuffer       stagingBuffer;
    VkDeviceMemory stagingBufferMemory;

    Utils::CreateVKBuffer(
        bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

    void* data;
    vkMapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, 0, bufferSize, 0, &data);

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBuffer, &memRequirements);
    memcpy_s(
        data,
        memRequirements.size,
        m_Vertices.data(),
        (size_t)bufferSize); // Copy the vertex data to the GPU using the mapped
                             // "data" pointer.
    vkUnmapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory);

    // The following buffer is not visible to CPU.
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | GeometryBufferUsage();
    Utils::CreateVKBuffer(bufferSize, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_Buffer, m_BufferMemory);
    m_DeviceAddress = QueryDeviceAddress(m_Buffer, usage);

    Utils::CopyBuffer(stagingBuffer, m_Buffer, bufferSize);

    vkDestroyBuffer(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBuffer, nullptr);
    vkFreeMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, nullptr);
}

VertexBuffer::VertexBuffer(const float* vertices, size_t bufferSize)
{
    // The buffer we create on host side.
    VkBuffer       stagingBuffer;
    VkDeviceMemory stagingBufferMemory;

    Utils::CreateVKBuffer(
        bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

    void* data;
    vkMapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, 0, bufferSize, 0, &data);

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBuffer, &memRequirements);
    memcpy_s(
        data,
        memRequirements.size,
        vertices,
        (size_t)bufferSize); // Copy the vertex data to the GPU using the mapped
                             // "data" pointer.
    vkUnmapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory);

    // The following buffer is not visible to CPU.
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | GeometryBufferUsage();
    Utils::CreateVKBuffer(bufferSize, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_Buffer, m_BufferMemory);
    m_DeviceAddress = QueryDeviceAddress(m_Buffer, usage);

    Utils::CopyBuffer(stagingBuffer, m_Buffer, bufferSize);

    vkDestroyBuffer(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBuffer, nullptr);
    vkFreeMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, nullptr);
}

VertexBuffer::~VertexBuffer()
{
    vkDestroyBuffer(EngineInternal::GetContext().GetDevice()->GetVKDevice(), m_Buffer, nullptr);
    vkFreeMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), m_BufferMemory, nullptr);
}

VkDeviceAddress VertexBuffer::GetDeviceAddress() const
{
    ENSURE(m_DeviceAddress != 0, "Vertex buffer has no device address: it's only created with one when ray tracing is enabled.");
    return m_DeviceAddress;
}

IndexBuffer::IndexBuffer(const std::vector<uint32_t>& indices) : m_Indices(indices)
{
    VkDeviceSize bufferSize = sizeof(m_Indices[0]) * m_Indices.size();

    VkBuffer       stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    Utils::CreateVKBuffer(
        bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

    void* data;
    vkMapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, m_Indices.data(), (size_t)bufferSize);
    vkUnmapMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory);

    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | GeometryBufferUsage();
    Utils::CreateVKBuffer(bufferSize, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_Buffer, m_BufferMemory);
    m_DeviceAddress = QueryDeviceAddress(m_Buffer, usage);

    Utils::CopyBuffer(stagingBuffer, m_Buffer, bufferSize);

    vkDestroyBuffer(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBuffer, nullptr);
    vkFreeMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), stagingBufferMemory, nullptr);
}
IndexBuffer::~IndexBuffer()
{
    vkDestroyBuffer(EngineInternal::GetContext().GetDevice()->GetVKDevice(), m_Buffer, nullptr);
    vkFreeMemory(EngineInternal::GetContext().GetDevice()->GetVKDevice(), m_BufferMemory, nullptr);
}

VkDeviceAddress IndexBuffer::GetDeviceAddress() const
{
    ENSURE(m_DeviceAddress != 0, "Index buffer has no device address: it's only created with one when ray tracing is enabled.");
    return m_DeviceAddress;
}

// ── Buffer ──────────────────────────────────────────────────────────────────────────────────────────

Buffer::Buffer(VkDeviceSize InSize, VkBufferUsageFlags InUsage, VkMemoryPropertyFlags InMemory, const void* InInitialData)
    : _Size(InSize), _MemoryFlags(InMemory)
{
    const bool hostVisible = (InMemory & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    const bool needsStaging = InInitialData && !hostVisible;
    if (needsStaging)
    {
        InUsage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }

    Utils::CreateVKBuffer(_Size, InUsage, InMemory, _Buffer, _Memory);
    _DeviceAddress = QueryDeviceAddress(_Buffer, InUsage);

    if (!InInitialData)
    {
        return;
    }

    if (hostVisible)
    {
        Write(InInitialData, _Size);
        return;
    }

    // Device-local memory isn't CPU-writable: fill a host-visible copy and let the GPU copy it across.
    VkDevice       device = EngineInternal::GetContext().GetDevice()->GetVKDevice();
    VkBuffer       stagingBuffer;
    VkDeviceMemory stagingMemory;
    Utils::CreateVKBuffer(
        _Size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingMemory);

    void* mapped = nullptr;
    vkMapMemory(device, stagingMemory, 0, _Size, 0, &mapped);
    memcpy(mapped, InInitialData, static_cast<size_t>(_Size));
    vkUnmapMemory(device, stagingMemory);

    Utils::CopyBuffer(stagingBuffer, _Buffer, _Size); // submits and waits

    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingMemory, nullptr);
}

Buffer::~Buffer()
{
    // Caller guarantees the GPU is done with it (renderers wait for idle before releasing GPU resources).
    VkDevice device = EngineInternal::GetContext().GetDevice()->GetVKDevice();
    vkDestroyBuffer(device, _Buffer, nullptr);
    vkFreeMemory(device, _Memory, nullptr);
}

void Buffer::Write(const void* InData, VkDeviceSize InSize, VkDeviceSize InOffset)
{
    constexpr VkMemoryPropertyFlags kRequired = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    ENSURE((_MemoryFlags & kRequired) == kRequired, "Buffer::Write needs HOST_VISIBLE | HOST_COHERENT memory.");
    ENSURE(InOffset + InSize <= _Size, "Buffer::Write past the end of the buffer.");

    VkDevice device = EngineInternal::GetContext().GetDevice()->GetVKDevice();
    void*    mapped = nullptr;
    vkMapMemory(device, _Memory, InOffset, InSize, 0, &mapped);
    memcpy(mapped, InData, static_cast<size_t>(InSize));
    vkUnmapMemory(device, _Memory);
}

VkDeviceAddress Buffer::GetDeviceAddress() const
{
    ENSURE(_DeviceAddress != 0, "Buffer has no device address: create it with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT.");
    return _DeviceAddress;
}
