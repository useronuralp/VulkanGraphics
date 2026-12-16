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
// DepthOfFieldPass
// -------------------------------------------------------------------------------------------------
// Bokeh depth of field: blurs the image by how far each pixel's depth is from the focal depth, like a camera lens
// (bokehPass.frag). Reads a colour image and the scene depth, writes its own colour image.
// -------------------------------------------------------------------------------------------------
class DepthOfFieldPass
{
   public:
    DepthOfFieldPass(VulkanContext& InContext, const DescriptorPool& InPool);
    ~DepthOfFieldPass();

    // What to blur and the depth to blur it by. (Re)creates the output at the colour image's size, so call it again
    // whenever the inputs are recreated (window resize). The GPU must not be using the pass.
    void SetInputs(const Ref<Image>& InColor, const Ref<Image>& InDepth);

    // InColor/InDepth: the graph resources of the images given to SetInputs. Returns the output's.
    // InNear/InFar: the camera's clip planes, to turn depth buffer values back into distances.
    RGResource* AddToGraph(RenderGraph& InGraph, RGResource* InColor, RGResource* InDepth, float InNear, float InFar);

    // Off: the renderer skips the pass and shows its input instead.
    bool              IsEnabled() const;
    const Ref<Image>& GetOutput() const;

    void DrawImGui();

    // bokehPass.frag's push constants.
    struct PushConstants
    {
        glm::vec2 FramebufferSize;
        float     CameraNear;
        float     CameraFar;
        float     FocalDepth;
        float     FocalLength;
        float     FStop;
        uint32_t  ShowFocus;
    };

   private:
    VulkanContext& _Context;

    Unique<RenderPass>       _RenderPass;
    Ref<Image>               _Output;
    Ref<Framebuffer>         _Framebuffer;
    Ref<Pipeline>            _Pipeline;
    Ref<DescriptorSetLayout> _SetLayout;
    VkDescriptorSet          _Set     = VK_NULL_HANDLE; // binding 0: the colour input, binding 1: the depth
    VkSampler                _Sampler = VK_NULL_HANDLE; // linear, clamped; both inputs

    // ImGui
    bool  _Enabled     = true;
    bool  _ShowFocus   = false;
    float _FocalDepth  = 1.5f;
    float _FocalLength = 15.0f;
    float _FStop       = 6.0f;
};
static_assert(sizeof(DepthOfFieldPass::PushConstants) == 32, "Must match the push_constant block in bokehPass.frag.");
