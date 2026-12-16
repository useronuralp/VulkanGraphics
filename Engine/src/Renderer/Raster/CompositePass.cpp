#include "CompositePass.h"

#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "Framebuffer.h"
#include "Image.h"
#include "Pipeline.h"
#include "Renderer/RenderPass.h"
#include "Utils.h"
#include "VulkanContext.h"

#include <imgui_impl_vulkan.h>

CompositePass::CompositePass(VulkanContext& InContext, const DescriptorPool& InPool, RenderPass& InSwapchainRenderPass)
    : _Context(InContext), _RenderPass(InSwapchainRenderPass)
{
    _SetLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    });
    _Set     = InPool.Allocate(*_SetLayout);
    _Sampler = Utils::CreateSampler(ImageType::COLOR, VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_FALSE);

    _Pipeline = PipelineBuilder(_Context)
                    .SetRenderPass(_RenderPass.GetHandle())
                    .SetDescriptorSetLayout(_SetLayout)
                    .SetVertexShader("assets/shaders/quadRenderVERT.spv")
                    .SetFragmentShader("assets/shaders/swapchainFRAG.spv")
                    .Build();
}

CompositePass::~CompositePass()
{
    vkDestroySampler(_Context.GetDevice()->GetVKDevice(), _Sampler, nullptr);
}

void CompositePass::SetSource(const Ref<Image>& InImage)
{
    if (InImage == _Source)
    {
        return;
    }

    // A set can't be rewritten while a submitted command buffer still uses it.
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());
    Utils::UpdateDescriptorSet(_Set, _Sampler, InImage->GetImageView(), 0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    _Source = InImage;
}

void CompositePass::AddToGraph(RenderGraph& InGraph, RGResource* InSource, RGResource* InTarget, const Ref<Framebuffer>& InFramebuffer)
{
    InGraph.AddPass(
        "Swapchain / Present",
        [&](RGPass& pass)
        {
            pass.Reads      = { InSource };
            pass.Writes     = { InTarget };
            pass.RecordFunc = [this, framebuffer = InFramebuffer](VkCommandBuffer cmd)
            {
                _RenderPass.Begin(cmd, *framebuffer, "Swapchain Pass");

                CommandBuffer::BindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _Pipeline);
                CommandBuffer::SetViewportAndScissor(cmd, { framebuffer->GetWidth(), framebuffer->GetHeight() });
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _Pipeline->GetPipelineLayout(), 0, 1, &_Set, 0, nullptr);
                vkCmdDraw(cmd, 3, 1, 0, 0); // fullscreen triangle

                ImGui::Render();
                ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);

                _RenderPass.End(cmd);
            };
        });
}
