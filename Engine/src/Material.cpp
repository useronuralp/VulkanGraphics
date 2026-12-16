// Material.cpp
#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "Material.h"
#include "Pipeline.h"

Material::Material(const std::string& InName, Ref<Pipeline> InPipeline) : _Name(InName), _Pipeline(InPipeline)
{
}

void Material::Bind(VkCommandBuffer InCmd)
{
    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _Pipeline);
}

Ref<Pipeline> Material::GetPipeline() const
{
    return _Pipeline;
}

Ref<DescriptorSetLayout> Material::GetLayout() const
{
    return _Pipeline->GetDescriptorSetLayout();
}

VkPipelineLayout Material::GetPipelineLayout() const
{
    return _Pipeline->GetPipelineLayout();
}

const std::string& Material::GetName() const
{
    return _Name;
}

const VertexLayout* Material::GetVertexLayout() const
{
    return _Pipeline->GetVertexLayout();
}