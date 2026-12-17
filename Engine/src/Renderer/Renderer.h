#pragma once

#include "RendererType.h"
#include "core.h"

#include <imgui_impl_vulkan.h>

class RenderPass;
class VulkanContext;
class Swapchain;
class Framebuffer;
class Camera;
class Scene;

class RendererInterface
{
   public:
    virtual ~RendererInterface()                           = default;

    virtual void Init()                                    = 0;
    virtual bool BeginFrame()                              = 0;
    virtual void Update(float InDeltaTime)                 = 0;
    virtual void RenderFrame()                             = 0;
    virtual void EndFrame()                                = 0;
    virtual void InitImGui()                               = 0;
    virtual void RenderImGui()                             = 0;
    virtual void Cleanup()                                 = 0;

    virtual void       SetScene(const Ref<Scene>& InScene) = 0;
    virtual Ref<Scene> GetScene() const                    = 0;

    // Which renderer type, i.e Rasterizer, PathTracer
    virtual RendererType GetType() const = 0;
};

// -------------------------------------------------------------------------------------------------
// VulkanRendererBase
// -------------------------------------------------------------------------------------------------
// Everything needed to get pixels on screen that does NOT depend on how those pixels are produced:
// swapchain acquire / submit / present, the swapchain render pass + framebuffers, per-frame command
// buffers, ImGui, and window-resize handling. (This used to be VulkanRasterizer, but none of it is
// raster-specific.) Both VulkanForwardRenderer (ForwardRenderer.h) and VulkanPathTracer build on it.
// -------------------------------------------------------------------------------------------------
class VulkanRendererBase : public RendererInterface
{
   public:
    VulkanRendererBase(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);
    virtual ~VulkanRendererBase() = default;

    // RendererInterface — shared implementations
    bool BeginFrame() override;
    void Update(float InDeltaTime) override;
    void EndFrame() override;
    void InitImGui() override;
    void RenderImGui() override;
    void Cleanup() override;

    // Scene
    void       SetScene(const Ref<Scene>& InScene) override;
    Ref<Scene> GetScene() const override;

   protected:
    void HandleWindowResize(VkResult InResult);
    void UpdateViewport_Scissor();
    void CreateSwapchainRenderPass();
    void CreateSwapchainFramebuffers();
    void CreateCommandBuffers();

    // Subclass must implement — called during resize
    virtual void OnResize() = 0;

    VulkanContext& _Context;
    Ref<Swapchain> _Swapchain;
    Ref<Camera>    _Camera;
    Ref<Scene>     _Scene;

    // Swapchain
    Unique<RenderPass>            _SwapchainRenderPass;
    std::vector<Ref<Framebuffer>> _SwapchainFramebuffers;
    uint32_t                      _CurrentSwapchainImageIndex = 0;

    // Viewport
    VkViewport _DynamicViewport{};
    VkRect2D   _DynamicScissor{};

    // Command buffers
    VkCommandBuffer _CmdBuffers[MAX_FRAMES_IN_FLIGHT];
    VkCommandPool   _CmdPool;

    // ImGui
    VkDescriptorPool          _ImGuiPool;
    ImGui_ImplVulkan_InitInfo _ImGuiInitInfo;

    float _DeltaTime  = 0.0f;
    int   _FrameCount = 0;
};
