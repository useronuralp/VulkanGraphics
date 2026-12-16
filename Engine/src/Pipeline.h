#pragma once
#include "Model.h"
#include "core.h"

#include <optional>
#include <vulkan/vulkan.h>

class DescriptorSetLayout;
class VulkanContext;

struct PipelineBuildConfig
{
    VkRenderPass                                   RenderPass          = VK_NULL_HANDLE;
    Ref<DescriptorSetLayout>                       DescriptorSetLayout = nullptr;
    std::string                                    VertexShaderPath;
    std::string                                    FragmentShaderPath;
    std::string                                    GeometryShaderPath;
    VkPolygonMode                                  PolygonMode             = VK_POLYGON_MODE_FILL;
    VkCullModeFlags                                CullMode                = VK_CULL_MODE_NONE;
    VkFrontFace                                    FrontFace               = VK_FRONT_FACE_CLOCKWISE;
    VkBool32                                       EnableDepthBias         = VK_FALSE;
    float                                          DepthBiasConstantFactor = 0.0f;
    float                                          DepthBiasClamp          = 0.0f;
    float                                          DepthBiasSlopeFactor    = 0.0f;
    VkBool32                                       EnableDepthTesting      = VK_FALSE;
    VkBool32                                       EnableDepthWriting      = VK_FALSE;
    VkCompareOp                                    DepthCompareOp          = VK_COMPARE_OP_NEVER;
    uint32_t                                       ViewportWidth           = UINT32_MAX;
    uint32_t                                       ViewportHeight          = UINT32_MAX;
    std::vector<VkPushConstantRange>               PushConstantRanges;
    VkPrimitiveTopology                            PrimitiveTopology         = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineColorBlendAttachmentState            ColorBlendAttachmentState = {};
    std::vector<VkVertexInputBindingDescription>   VertexBindings;
    std::vector<VkVertexInputAttributeDescription> VertexAttributes;
    std::vector<VkDynamicState>                    DynamicStates;
    bool                                           EnableDynamicStates = false;
    // The model vertex layout VertexBindings/VertexAttributes were made from (PipelineBuilder::SetVertexLayout).
    // Unset for pipelines that don't draw models (fullscreen passes, particles).
    std::optional<VertexLayout> MeshVertexLayout;
};

class Pipeline
{
   public:
   public:
    Pipeline(VulkanContext& InContext, const PipelineBuildConfig& InConfig);
    ~Pipeline();
    void Resize();

    VkPipeline               GetHandle() const;
    VkPipelineLayout         GetPipelineLayout() const;
    Ref<DescriptorSetLayout> GetDescriptorSetLayout() const;
    // The model vertex layout this pipeline reads, or null if it wasn't built with SetVertexLayout.
    const VertexLayout* GetVertexLayout() const;

   private:
    void           Init();
    void           Cleanup();
    VkShaderModule CreateShaderModule(const std::vector<char>& InShaderCode);

   private:
    VkPipeline          _Pipeline;
    VkPipelineLayout    _PipelineLayout;
    PipelineBuildConfig _Config;
    VulkanContext&      _Context;
};

class PipelineBuilder
{
   public:
    explicit PipelineBuilder(VulkanContext& InContext);

    // Required — no defaults for these.
    PipelineBuilder& SetRenderPass(VkRenderPass InRenderPass);
    PipelineBuilder& SetDescriptorSetLayout(Ref<DescriptorSetLayout> InLayout);
    PipelineBuilder& SetVertexShader(const std::string& InPath);
    PipelineBuilder& SetFragmentShader(const std::string& InPath);
    PipelineBuilder& SetGeometryShader(const std::string& InPath);

    // Not required - defaults provided for these, but you can override them if you want.
    PipelineBuilder& SetVertexBindings(const std::vector<VkVertexInputBindingDescription>& InBindings);
    PipelineBuilder& SetVertexAttributes(const std::vector<VkVertexInputAttributeDescription>& InAttributes);
    // Vertex input for models with InLayout: binding 0 with the layout's stride, plus the attributes in InAttributes
    // (NONE = all the layout stores) at fixed shader locations: 0 position, 1 UV, 2 normal, 3 tangent, 4 bitangent.
    // The pipeline remembers InLayout, so models with any other layout can be caught before they're drawn with it.
    PipelineBuilder& SetVertexLayout(const VertexLayout& InLayout, LoadingFlags InAttributes);

    PipelineBuilder& SetDepthTest(VkBool32 InEnable);
    PipelineBuilder& SetDepthWrite(VkBool32 InEnable);
    PipelineBuilder& SetDepthCompareOp(VkCompareOp InOp);
    PipelineBuilder& SetDepthBias(float InConstantFactor, float InClamp, float InSlopeFactor);

    PipelineBuilder& SetBlending(VkBool32 InEnable);
    PipelineBuilder& SetAlphaBlendFactors(VkBlendFactor InSrc, VkBlendFactor InDst);

    PipelineBuilder& SetCullMode(VkCullModeFlags InMode);
    PipelineBuilder& SetFrontFace(VkFrontFace InFace);
    PipelineBuilder& SetPolygonMode(VkPolygonMode InMode);

    PipelineBuilder& AddPushConstant(VkShaderStageFlags InStage, uint32_t InOffset, uint32_t InSize);
    PipelineBuilder& SetTopology(VkPrimitiveTopology InTopology);

    PipelineBuilder& SetFixedViewport(uint32_t InWidth, uint32_t InHeight);
    PipelineBuilder& SetDynamicStatesEnabled(bool InEnable);
    PipelineBuilder& SetDynamicStates(const std::vector<VkDynamicState>& InDynamicStates);

    Ref<Pipeline> Build();

   private:
    VulkanContext&      _Context;
    PipelineBuildConfig _Config;
};
