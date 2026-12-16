#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class Pipeline;
struct DescriptorBinding
{
    uint32_t           Binding;
    VkDescriptorType   Type;
    uint32_t           Count = 1;
    VkShaderStageFlags ShaderStage;
    // Descriptor-indexing behaviour for this binding, e.g. PARTIALLY_BOUND: array elements the shaders never
    // read may be left unwritten. Needs the matching Vulkan 1.2 device feature enabled.
    VkDescriptorBindingFlags Flags = 0;
};

class DescriptorSetLayout
{
   public:
    DescriptorSetLayout() = default;
    DescriptorSetLayout(const std::vector<DescriptorBinding>& InBindings);
    ~DescriptorSetLayout();
    DescriptorSetLayout(const VkDescriptorSetLayout& layout);
    VkDescriptorSetLayout& GetDescriptorLayout();

   private:
    VkDescriptorSetLayout          _Layout = VK_NULL_HANDLE;
    std::vector<DescriptorBinding> _Bindings;
};

class DescriptorPool
{
   public:
    DescriptorPool() = default;
    DescriptorPool(const VkDescriptorPool& pool) : _DescriptorPool(pool) {};
    DescriptorPool(uint32_t maximumDescriptorCount, std::vector<VkDescriptorType> dscTypes);
    // Explicit capacity per descriptor type, for when 50 of each (the constructor above) isn't the right amount.
    DescriptorPool(uint32_t InMaxSets, const std::vector<VkDescriptorPoolSize>& InPoolSizes);
    ~DescriptorPool();

    const VkDescriptorPool& GetDescriptorPool() const;
    // One set with InLayout. Freed with the pool.
    VkDescriptorSet Allocate(DescriptorSetLayout& InLayout) const;

   private:
    VkDescriptorPool _DescriptorPool = VK_NULL_HANDLE;
};
