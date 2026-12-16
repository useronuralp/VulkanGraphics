#include "DepthOfFieldPass.h"

#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "Framebuffer.h"
#include "Image.h"
#include "Pipeline.h"
#include "Renderer/RenderPass.h"
#include "Utils.h"
#include "VulkanContext.h"

#include <imgui.h>

DepthOfFieldPass::DepthOfFieldPass(VulkanContext& InContext, const DescriptorPool& InPool) : _Context(InContext)
{
    RenderPass::AttachmentInfo colorAttachment{
        VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, { 0.0f, 0.0f, 0.0f, 1.0f }
    };

    VkSubpassDependency dep{};
    dep.srcSubpass      = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass      = 0;
    dep.srcStageMask    = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.srcAccessMask   = VK_ACCESS_SHADER_READ_BIT;
    dep.dstStageMask    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask   = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    dep.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    _RenderPass = make_u<RenderPass>(_Context, RenderPass::CreateInfo{ { colorAttachment }, { dep }, false, "Bokeh Pass" });

    _SetLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    });
    _Set     = InPool.Allocate(*_SetLayout);
    _Sampler = Utils::CreateSampler(ImageType::COLOR, VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_FALSE);

    _Pipeline = PipelineBuilder(_Context)
                    .SetRenderPass(_RenderPass->GetHandle())
                    .SetDescriptorSetLayout(_SetLayout)
                    .SetVertexShader("assets/shaders/quadRenderVERT.spv")
                    .SetFragmentShader("assets/shaders/bokehPassFRAG.spv")
                    .SetDepthTest(VK_FALSE)
                    .SetDepthWrite(VK_FALSE)
                    .AddPushConstant(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants))
                    .Build();
}

DepthOfFieldPass::~DepthOfFieldPass()
{
    vkDestroySampler(_Context.GetDevice()->GetVKDevice(), _Sampler, nullptr);
}

void DepthOfFieldPass::SetInputs(const Ref<Image>& InColor, const Ref<Image>& InDepth)
{
    const uint32_t width  = InColor->GetWidth();
    const uint32_t height = InColor->GetHeight();

    _Output      = make_s<Image>(width, height, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ImageType::COLOR);
    _Framebuffer = make_s<Framebuffer>(_RenderPass->GetHandle(), std::vector<VkImageView>{ _Output->GetImageView() }, width, height);

    Utils::UpdateDescriptorSet(_Set, _Sampler, InColor->GetImageView(), 0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Utils::UpdateDescriptorSet(_Set, _Sampler, InDepth->GetImageView(), 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
}

RGResource* DepthOfFieldPass::AddToGraph(RenderGraph& InGraph, RGResource* InColor, RGResource* InDepth, float InNear, float InFar)
{
    const uint32_t width  = _Output->GetWidth();
    const uint32_t height = _Output->GetHeight();
    RGResource*    output = InGraph.CreateTexture("SceneColorHDRDoF", _Output->GetVKImage(), VK_FORMAT_R16G16B16A16_SFLOAT, width, height, true);

    PushConstants params;
    params.FramebufferSize = glm::vec2(static_cast<float>(width), static_cast<float>(height));
    params.CameraNear      = InNear;
    params.CameraFar       = InFar;
    params.FocalDepth      = _FocalDepth;
    params.FocalLength     = _FocalLength;
    params.FStop           = _FStop;
    params.ShowFocus       = _ShowFocus ? 1u : 0u;

    InGraph.AddPass(
        "Bokeh / DOF",
        [&](RGPass& pass)
        {
            pass.Reads      = { InColor, InDepth };
            pass.Writes     = { output };
            pass.RecordFunc = [this, params](VkCommandBuffer cmd)
            {
                _RenderPass->Begin(cmd, *_Framebuffer, "DOF Pass");
                CommandBuffer::BindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _Pipeline);
                CommandBuffer::SetViewportAndScissor(cmd, { _Framebuffer->GetWidth(), _Framebuffer->GetHeight() });
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _Pipeline->GetPipelineLayout(), 0, 1, &_Set, 0, nullptr);
                CommandBuffer::PushConstants(cmd, _Pipeline->GetPipelineLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(params), &params);
                vkCmdDraw(cmd, 3, 1, 0, 0); // fullscreen triangle
                _RenderPass->End(cmd);
            };
        });

    return output;
}

bool DepthOfFieldPass::IsEnabled() const
{
    return _Enabled;
}

const Ref<Image>& DepthOfFieldPass::GetOutput() const
{
    return _Output;
}

void DepthOfFieldPass::DrawImGui()
{
    ImGui::Checkbox("Enable Depth of Field", &_Enabled);
    ImGui::Checkbox("Show DOF focus", &_ShowFocus);
    ImGui::DragFloat("Focal Depth", &_FocalDepth, 0.01f, -10, 10);
    ImGui::DragFloat("Focal Length", &_FocalLength, 0.01f, -10, 10);
    ImGui::DragFloat("Fstop", &_FStop, 0.01f, -10, 10);
}
