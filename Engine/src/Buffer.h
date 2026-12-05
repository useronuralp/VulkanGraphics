#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class DescriptorSet;
class VertexBuffer
{
   public:
    VertexBuffer(const std::vector<float>& vertices);
    VertexBuffer(const float* vertices, size_t bufferSize);
    ~VertexBuffer();
    const std::vector<float>& GetVertices()
    {
        return m_Vertices;
    }
    const VkBuffer& GetVKBuffer()
    {
        return m_Buffer;
    }
    // GPU address of the first byte. Only exists when ray tracing is enabled (see GeometryBufferUsage in Buffer.cpp).
    VkDeviceAddress GetDeviceAddress() const;

   private:
    VkBuffer           m_Buffer        = VK_NULL_HANDLE;
    VkDeviceMemory     m_BufferMemory  = VK_NULL_HANDLE;
    VkDeviceAddress    m_DeviceAddress = 0;
    std::vector<float> m_Vertices;
};

class IndexBuffer
{
   public:
    IndexBuffer(const std::vector<uint32_t>& indices);
    ~IndexBuffer();
    const std::vector<uint32_t>& GetIndices()
    {
        return m_Indices;
    }
    const VkBuffer& GetVKBuffer()
    {
        return m_Buffer;
    }
    // GPU address of the first byte. Only exists when ray tracing is enabled (see GeometryBufferUsage in Buffer.cpp).
    VkDeviceAddress GetDeviceAddress() const;

   private:
    VkBuffer              m_Buffer        = VK_NULL_HANDLE;
    VkDeviceMemory        m_BufferMemory  = VK_NULL_HANDLE;
    VkDeviceAddress       m_DeviceAddress = 0;
    std::vector<uint32_t> m_Indices;
};

// -------------------------------------------------------------------------------------------------
// Buffer
// -------------------------------------------------------------------------------------------------
// A VkBuffer that owns its memory. VertexBuffer/IndexBuffer are this plus a fixed usage. Everything else the
// path tracer needs (acceleration-structure storage, build scratch, instance lists, the SBT, lookup tables)
// is just "N bytes with these usage flags", so it gets one class rather than one per kind.
// -------------------------------------------------------------------------------------------------
class Buffer
{
   public:
    // InInitialData (optional, InSize bytes) is copied in: directly when the memory is host-visible, otherwise
    // through a temporary staging buffer (TRANSFER_DST is added to the usage for that).
    Buffer(VkDeviceSize InSize, VkBufferUsageFlags InUsage, VkMemoryPropertyFlags InMemory, const void* InInitialData = nullptr);
    ~Buffer();

    Buffer(const Buffer&)            = delete;
    Buffer& operator=(const Buffer&) = delete;

    // CPU write into HOST_VISIBLE | HOST_COHERENT memory (coherent: no explicit flush needed).
    void Write(const void* InData, VkDeviceSize InSize, VkDeviceSize InOffset = 0);

    VkBuffer GetVKBuffer() const
    {
        return _Buffer;
    }
    VkDeviceSize GetSize() const
    {
        return _Size;
    }
    // Only for buffers created with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT.
    VkDeviceAddress GetDeviceAddress() const;

   private:
    VkBuffer              _Buffer        = VK_NULL_HANDLE;
    VkDeviceMemory        _Memory        = VK_NULL_HANDLE;
    VkDeviceSize          _Size          = 0;
    VkMemoryPropertyFlags _MemoryFlags   = 0;
    VkDeviceAddress       _DeviceAddress = 0;
};
