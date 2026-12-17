#include "Camera.h"
#include "CommandBuffer.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Framebuffer.h"
#include "Instance.h"
#include "PhysicalDevice.h"
#include "Renderer.h"
#include "Renderer/RenderPass.h"
#include "Scene.h"
#include "Surface.h"
#include "Swapchain.h"
#include "VulkanContext.h"
#include "Window.h"

#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

// VulkanRendererBase
VulkanRendererBase::VulkanRendererBase(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera)
    : _Context(InContext), _Swapchain(InSwapchain), _Camera(InCamera)
{
}

bool VulkanRendererBase::BeginFrame()
{
    const auto  device     = _Context.GetDevice()->GetVKDevice();
    const auto& sFrameSync = EngineInternal::GetFrameSync();

    vkWaitForFences(device, 1, &sFrameSync.InFlightFences[sFrameSync.CurrentBufferIndex], VK_TRUE, UINT64_MAX);
    vkResetFences(device, 1, &sFrameSync.InFlightFences[sFrameSync.CurrentBufferIndex]);

    VkResult result = vkAcquireNextImageKHR(
        device, _Swapchain->GetHandle(), UINT64_MAX, sFrameSync.AcquireFinishedSemaphores[sFrameSync.CurrentBufferIndex], VK_NULL_HANDLE, &_CurrentSwapchainImageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || _Context.GetWindow()->IsWindowResized())
    {
        HandleWindowResize(result);
        return false;
    }

    if (result != VK_SUCCESS)
    {
        ENSURE(false, "Failed to acquire next image.");
        return false;
    }
    return true;
}

// The renderers check there is a scene before calling this.
void VulkanRendererBase::Update(float InDeltaTime)
{
    _DeltaTime = InDeltaTime;
    _FrameCount++;

    // What the scene does by itself each frame: particles, and every object's own update callback. Before the renderer
    // reads the scene, so whatever the callbacks move shows up this frame.
    _Scene->Update(InDeltaTime);
}

void VulkanRendererBase::EndFrame()
{
    if (!ImGui::GetIO().WantCaptureMouse)
    {
        _Camera->OnUpdate(_DeltaTime);
    }

    auto queue                        = _Context.GetDevice()->GetGraphicsQueue();

    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    VkSubmitInfo         submitInfo{};

    const auto& sFrameSync          = EngineInternal::GetFrameSync();

    submitInfo.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount   = 1;
    submitInfo.pWaitSemaphores      = &sFrameSync.AcquireFinishedSemaphores[sFrameSync.CurrentBufferIndex];
    submitInfo.pWaitDstStageMask    = waitStages;
    submitInfo.commandBufferCount   = 1;
    submitInfo.pCommandBuffers      = &_CmdBuffers[sFrameSync.CurrentBufferIndex];
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores    = &sFrameSync.RenderingCompleteSemaphores[_CurrentSwapchainImageIndex];

    ENSURE(vkQueueSubmit(queue, 1, &submitInfo, sFrameSync.InFlightFences[sFrameSync.CurrentBufferIndex]) == VK_SUCCESS, "Failed to submit draw command buffer!");

    VkSwapchainKHR   swapchain = _Swapchain->GetHandle();
    VkPresentInfoKHR presentInfo{};

    presentInfo.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores    = &sFrameSync.RenderingCompleteSemaphores[_CurrentSwapchainImageIndex];
    presentInfo.swapchainCount     = 1;
    presentInfo.pSwapchains        = &swapchain;
    presentInfo.pImageIndices      = &_CurrentSwapchainImageIndex;
    presentInfo.pResults           = nullptr;

    // OUT_OF_DATE / SUBOPTIMAL: the window changed size between acquiring this image and presenting it. Not an error:
    // the swapchain no longer matches the window and has to be recreated. Once out of date, the next
    // vkAcquireNextImageKHR reports it too (and the resize callback has set IsWindowResized), so BeginFrame's
    // HandleWindowResize does the recreation, the same way it does for a resize noticed at acquire time.
    VkResult result = vkQueuePresentKHR(queue, &presentInfo);
    ENSURE(result == VK_SUCCESS || result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR, "Failed to present swap chain image!");
}

void VulkanRendererBase::InitImGui()
{
    VkDescriptorPoolSize pool_sizes[]    = { { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
                                             { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
                                             { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
                                             { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
                                             { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
                                             { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 } };

    VkDescriptorPoolCreateInfo pool_info = {};
    pool_info.sType                      = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags                      = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets                    = 1000;
    pool_info.poolSizeCount              = std::size(pool_sizes);
    pool_info.pPoolSizes                 = pool_sizes;

    ENSURE(vkCreateDescriptorPool(_Context.GetDevice()->GetVKDevice(), &pool_info, nullptr, &_ImGuiPool) == VK_SUCCESS, "Failed to initialize imgui pool");

    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForVulkan(_Context.GetWindow()->GetNativeWindow(), true);

    _ImGuiInitInfo.Instance       = _Context.GetInstance()->GetVkInstance();
    _ImGuiInitInfo.PhysicalDevice = _Context.GetPhysicalDevice()->GetVKPhysicalDevice();
    _ImGuiInitInfo.Device         = _Context.GetDevice()->GetVKDevice();
    _ImGuiInitInfo.Queue          = _Context.GetDevice()->GetGraphicsQueue();
    _ImGuiInitInfo.DescriptorPool = _ImGuiPool;
    _ImGuiInitInfo.MinImageCount  = 3;
    _ImGuiInitInfo.ImageCount     = 3;
    _ImGuiInitInfo.MSAASamples    = VK_SAMPLE_COUNT_1_BIT;

    ImGui_ImplVulkan_Init(&_ImGuiInitInfo, _SwapchainRenderPass->GetHandle());

    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontFromFileTTF((std::string(SOLUTION_DIR) + "Engine/assets/resources/Open_Sans/static/OpenSans/OpenSans-Regular.ttf").c_str(), 30);

    VkCommandBuffer singleCmdBuffer;
    VkCommandPool   singleCmdPool;
    CommandBuffer::CreateCommandBufferPool(_Context._QueueFamilies.TransferFamily, singleCmdPool);
    CommandBuffer::CreateCommandBuffer(singleCmdBuffer, singleCmdPool);
    CommandBuffer::BeginRecording(singleCmdBuffer);

    ImGui_ImplVulkan_CreateFontsTexture(singleCmdBuffer);

    CommandBuffer::EndRecording(singleCmdBuffer);
    CommandBuffer::Submit(singleCmdBuffer, _Context.GetDevice()->GetTransferQueue());
    CommandBuffer::FreeCommandBuffer(singleCmdBuffer, singleCmdPool, _Context.GetDevice()->GetTransferQueue());
    CommandBuffer::DestroyCommandPool(singleCmdPool);
}

void VulkanRendererBase::RenderImGui()
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void VulkanRendererBase::Cleanup()
{
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
    {
        CommandBuffer::FreeCommandBuffer(_CmdBuffers[i], _CmdPool, _Context.GetDevice()->GetGraphicsQueue());
    }
    CommandBuffer::DestroyCommandPool(_CmdPool);

    ImGui_ImplVulkan_DestroyFontUploadObjects();
    vkDestroyDescriptorPool(_Context.GetDevice()->GetVKDevice(), _ImGuiPool, nullptr);
    ImGui_ImplVulkan_Shutdown();
}

void VulkanRendererBase::SetScene(const Ref<Scene>& InScene)
{
    _Scene = InScene;
}

Ref<Scene> VulkanRendererBase::GetScene() const
{
    return _Scene;
}

void VulkanRendererBase::UpdateViewport_Scissor()
{
    _DynamicViewport.x            = 0.0f;
    _DynamicViewport.y            = 0.0f;
    _DynamicViewport.width        = (float)_Context.GetSurface()->GetVKExtent().width;
    _DynamicViewport.height       = (float)_Context.GetSurface()->GetVKExtent().height;
    _DynamicViewport.minDepth     = 0.0f;
    _DynamicViewport.maxDepth     = 1.0f;

    _DynamicScissor.offset        = { 0, 0 };
    _DynamicScissor.extent.width  = _Context.GetSurface()->GetVKExtent().width;
    _DynamicScissor.extent.height = _Context.GetSurface()->GetVKExtent().height;
}

void VulkanRendererBase::CreateSwapchainRenderPass()
{
    RenderPass::AttachmentInfo colorAttachment{ _Context.GetSurface()->GetVKSurfaceFormat().format,
                                                VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                                VK_ATTACHMENT_LOAD_OP_CLEAR,
                                                VK_ATTACHMENT_STORE_OP_STORE,
                                                { 0.0f, 0.0f, 0.0f, 0.0f } };

    VkSubpassDependency dep{};
    dep.srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass    = 0;
    dep.srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = 0;
    dep.dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    RenderPass::CreateInfo createInfo{ { colorAttachment }, { dep }, false, "Swapchain Render Pass" };

    _SwapchainRenderPass = std::make_unique<RenderPass>(_Context, createInfo);
}

void VulkanRendererBase::CreateSwapchainFramebuffers()
{
    _SwapchainFramebuffers.clear();

    for (auto imageView : _Swapchain->GetImageViews())
    {
        std::vector<VkImageView> attachments = { imageView };
        _SwapchainFramebuffers.push_back(
            make_s<Framebuffer>(_SwapchainRenderPass->GetHandle(), attachments, _Context.GetSurface()->GetVKExtent().width, _Context.GetSurface()->GetVKExtent().height));
    }
}

void VulkanRendererBase::CreateCommandBuffers()
{
    CommandBuffer::CreateCommandBufferPool(_Context._QueueFamilies.GraphicsFamily, _CmdPool);
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
        CommandBuffer::CreateCommandBuffer(_CmdBuffers[i], _CmdPool);
}

void VulkanRendererBase::HandleWindowResize(VkResult InResult)
{
    if (InResult == VK_ERROR_OUT_OF_DATE_KHR || _Context.GetWindow()->IsWindowResized() || InResult == VK_SUBOPTIMAL_KHR)
    {
        vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());

        int width = 0, height = 0;
        glfwGetFramebufferSize(_Context.GetWindow()->GetNativeWindow(), &width, &height);
        while (width == 0 || height == 0)
        {
            glfwGetFramebufferSize(_Context.GetWindow()->GetNativeWindow(), &width, &height);
            glfwWaitEvents();
        }

        _Swapchain->Recreate();

        UpdateViewport_Scissor();
        CreateSwapchainFramebuffers();

        // Subclass handles its own resize (HDR framebuffers, bloom, bokeh, etc.)
        OnResize();

        _Context.GetWindow()->OnResize();
        _Camera->SetViewportSize(_Context.GetSurface()->GetVKExtent().width, _Context.GetSurface()->GetVKExtent().height);
        ImGui::EndFrame();
    }
}
