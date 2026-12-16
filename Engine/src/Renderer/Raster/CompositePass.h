#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class DescriptorPool;
class DescriptorSetLayout;
class Framebuffer;
class Image;
class Pipeline;
class RenderGraph;
class RenderPass;
class VulkanContext;
struct RGResource;

// -------------------------------------------------------------------------------------------------
// CompositePass
// -------------------------------------------------------------------------------------------------
// The last pass: draws the finished HDR image into the swapchain image (swapchain.frag tonemaps it), then ImGui on top.
// -------------------------------------------------------------------------------------------------
class CompositePass
{
   public:
    // InSwapchainRenderPass: the renderer's, which the pass records into.
    CompositePass(VulkanContext& InContext, const DescriptorPool& InPool, RenderPass& InSwapchainRenderPass);
    ~CompositePass();

    // The image to show. Only does something when it differs from the current one: then it waits for the GPU to go
    // idle (the frames in flight read the old one through the same descriptor set) and rewrites the set. So call it
    // before recording starts.
    void SetSource(const Ref<Image>& InImage);

    // InSource: the graph resource of the image given to SetSource. InTarget: the swapchain image's, with the
    // framebuffer that wraps it. ImGui::Render runs inside, so every ImGui window must be built before Execute.
    void AddToGraph(RenderGraph& InGraph, RGResource* InSource, RGResource* InTarget, const Ref<Framebuffer>& InFramebuffer);

   private:
    VulkanContext& _Context;
    RenderPass&    _RenderPass;

    Ref<Pipeline>            _Pipeline;
    Ref<DescriptorSetLayout> _SetLayout;
    VkDescriptorSet          _Set     = VK_NULL_HANDLE;
    VkSampler                _Sampler = VK_NULL_HANDLE;
    // What _Set points at. Holding it also keeps the image alive while the set still refers to it.
    Ref<Image> _Source;
};
