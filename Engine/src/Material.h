// Material.h
#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class Pipeline;
class DescriptorSetLayout;
struct VertexLayout;

class Material
{
   public:
    Material(const std::string& InName, Ref<Pipeline> InPipeline);

    void                     Bind(VkCommandBuffer InCmd);
    Ref<Pipeline>            GetPipeline() const;
    Ref<DescriptorSetLayout> GetLayout() const;
    VkPipelineLayout         GetPipelineLayout() const;
    const std::string&       GetName() const;
    // The model vertex layout the material's pipeline reads (null if it doesn't draw models). Objects using the
    // material must have models with exactly this layout.
    const VertexLayout* GetVertexLayout() const;

   private:
    std::string              _Name;
    Ref<Pipeline>            _Pipeline;
};