#include "Camera.h"
#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "EngineInternal.h"
#include "ForwardRenderer.h"
#include "Framebuffer.h"
#include "Image.h"
#include "LightObject.h"
#include "Material.h"
#include "ParticleSystem.h"
#include "Renderer/Raster/Bloom.h"
#include "Renderer/Raster/CloudPass.h"
#include "Renderer/Raster/CompositePass.h"
#include "Renderer/Raster/DepthOfFieldPass.h"
#include "Renderer/Raster/ForwardScenePass.h"
#include "Renderer/Raster/ShadowPass.h"
#include "Renderer/RenderPass.h"
#include "Scene.h"
#include "Surface.h"
#include "Swapchain.h"
#include "VulkanContext.h"

#include <Curl.h>
#include <imgui.h>

VulkanForwardRenderer::VulkanForwardRenderer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera)
    : VulkanRendererBase(InContext, InSwapchain, InCamera)
{
}

VulkanForwardRenderer::~VulkanForwardRenderer() = default;

void VulkanForwardRenderer::Init()
{
    _RenderGraph = make_u<RenderGraph>(_Context);
    _StartTime   = std::chrono::steady_clock::now();

    CreateSwapchainRenderPass();
    CreateSwapchainFramebuffers();
    CreateCommandBuffers();

    _DescriptorPool = make_s<DescriptorPool>(
        200,
        std::vector<VkDescriptorType>{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                       VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                       VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       VK_DESCRIPTOR_TYPE_STORAGE_BUFFER });

    _FrameUniforms = make_u<FrameUniformBuffer>(_Context, sizeof(GlobalUniforms));

    _ShadowPass    = make_u<ShadowPass>(_Context, *_DescriptorPool, *_FrameUniforms);
    _ScenePass     = make_u<ForwardScenePass>(_Context, _DescriptorPool, *_FrameUniforms, *_ShadowPass);

    _CloudPass     = make_s<CloudPass>();
    _CloudPass->Create(_Context.GetDevice()->GetVKDevice(), _Context.GetSurface()->GetVKExtent(), _DescriptorPool->GetDescriptorPool());

    _DepthOfField = make_u<DepthOfFieldPass>(_Context, *_DescriptorPool);
    _Composite    = make_u<CompositePass>(_Context, *_DescriptorPool, *_SwapchainRenderPass);
    ConnectPostProcessing();

    // Particle motion noise (sparks, dust).
    CurlNoise::SetCurlSettings(false, 4.0f, 6, 1.0, 0.0);
}

void VulkanForwardRenderer::ConnectPostProcessing()
{
    // Bloom adds the glow (and the clouds) to the scene colour; depth of field then blurs that by the scene depth.
    _BloomPass = make_s<BloomPass>();
    _BloomPass->ConnectImageResourceToAddBloomTo(_ScenePass->GetColorImage(), _CloudPass);
    _DepthOfField->SetInputs(_BloomPass->GetPostProcessedImage(), _ScenePass->GetDepthImage());
}

void VulkanForwardRenderer::OnResize()
{
    // HandleWindowResize has waited for the GPU to go idle, so the old targets and sets are free to replace.
    _ScenePass->OnResize();
    ConnectPostProcessing();
    // The composite pass still points at the old image; the next RenderFrame's SetSource switches it.
}

void VulkanForwardRenderer::SetScene(const Ref<Scene>& InScene)
{
    VulkanRendererBase::SetScene(InScene);

    // The passes rewrite descriptor sets below, which the frames in flight may still be reading.
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());

    ENSURE(_Scene->GetDirectionalLight() != nullptr, "The forward renderer needs a directional light in the scene.");
    ENSURE(_Scene->GetPointLightCount() <= static_cast<int>(kMaxShadowedPointLights), "More point lights than the forward renderer shades: the extra ones are ignored.");

    _ShadowPass->CheckScene(*_Scene);
    _ScenePass->SetScene(*_Scene);
}

void VulkanForwardRenderer::RenderFrame()
{
    if (NOT ENSURE_CHECK(_Scene, "Scene wasn't valid, create a scene first to start rendering."))
    {
        return;
    }

    const uint32_t  curBufferIndex = EngineInternal::GetFrameSync().CurrentBufferIndex;
    VkCommandBuffer cmd            = _CmdBuffers[curBufferIndex];

    CommandBuffer::BeginRecording(cmd);

    BuildRenderGraph(curBufferIndex);
    if (NOT _RenderGraphCompiled)
    {
        _RenderGraph->DebugPrint();
        _RenderGraph->Compile();
        _RenderGraphCompiled = true;
    }
    _RenderGraph->Execute(cmd);

    CommandBuffer::EndRecording(cmd);
    _RenderGraph->Clear();
}

void VulkanForwardRenderer::Update(float InDeltaTime)
{
    if (NOT ENSURE_CHECK(_Scene, "Scene wasn't valid, create a scene first to start rendering."))
    {
        return;
    }

    VulkanRendererBase::Update(InDeltaTime); // the scene's own update: particles, object callbacks

    // Before the uniforms: the settings decide what they say (point shadows on/off) and which passes RenderFrame
    // records. Switching what the composite pass shows waits for the GPU (it rewrites a descriptor set the frames in
    // flight are using).
    DrawSettingsPanel();
    _Composite->SetSource(_DepthOfField->IsEnabled() ? _DepthOfField->GetOutput() : _BloomPass->GetPostProcessedImage());

    UpdateFrameUniforms(EngineInternal::GetFrameSync().CurrentBufferIndex);
}

void VulkanForwardRenderer::DrawSettingsPanel()
{
    ImGui::Begin("Renderer");
    _ShadowPass->DrawImGui();
    _DepthOfField->DrawImGui();
    ImGui::Text("Application average %.3f ms/frame (%.1f FPS)", 1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
    ImGui::End();
}

void VulkanForwardRenderer::UpdateFrameUniforms(uint32_t InFrame)
{
    const VkExtent2D extent             = _Context.GetSurface()->GetVKExtent();
    _Uniforms.viewMatrix                = _Camera->GetViewMatrix();
    _Uniforms.projMatrix                = _Camera->GetProjectionMatrix();
    _Uniforms.cameraPosition            = glm::vec4(_Camera->GetPosition(), 1.0f);
    _Uniforms.viewportDimension         = glm::vec4(static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 0.0f);

    const Ref<LightObject> sun          = _Scene->GetDirectionalLight();
    _Uniforms.dirLightPos               = glm::vec4(sun->GetPosition(), 1.0f);
    _Uniforms.directionalLightIntensity = glm::vec4(sun->GetIntensity());

    // Only as many point lights as there are shadow cubemaps: the PBR shader samples cubemap i for light i.
    const std::vector<Ref<LightObject>>& lights     = _Scene->GetPointLights();
    const uint32_t                       lightCount = std::min<uint32_t>(static_cast<uint32_t>(lights.size()), kMaxShadowedPointLights);
    for (uint32_t i = 0; i < lightCount; i++)
    {
        _Uniforms.pointLightPositions[i]   = glm::vec4(lights[i]->GetPosition(), 1.0f);
        _Uniforms.pointLightColors[i]      = glm::vec4(lights[i]->GetColor(), 1.0f);
        _Uniforms.pointLightIntensities[i] = glm::vec4(lights[i]->GetIntensity());
    }
    _Uniforms.pointLightCount = glm::vec4(static_cast<float>(lightCount));

    _ShadowPass->WriteUniforms(*_Scene, _Uniforms);

    _FrameUniforms->Upload(InFrame, &_Uniforms);
}

void VulkanForwardRenderer::BuildRenderGraph(uint32_t InFrame)
{
    const uint32_t   uniformOffset    = _FrameUniforms->GetDynamicOffset(InFrame);
    const VkExtent2D extent           = _Context.GetSurface()->GetVKExtent();

    const ShadowPass::Outputs shadows = _ShadowPass->AddToGraph(*_RenderGraph, *_Scene, uniformOffset);

    // Clouds (compute). Bloom composites them over the scene.
    RGResource* cloudColor =
        _RenderGraph->CreateTexture("CloudOutColorImage", _CloudPass->GetOutputColorImage(), VK_FORMAT_R16G16B16A16_SFLOAT, extent.width, extent.height, false);
    RGResource* cloudTransmittance = _RenderGraph->CreateTexture(
        "CloudOutTransmittanceImage", _CloudPass->GetOutputTransmittanceImage(), VK_FORMAT_R16G16B16A16_SFLOAT, extent.width, extent.height, false);

    CloudPass::PushConstants clouds{};
    clouds.invViewProj = glm::inverse(_Uniforms.projMatrix * _Uniforms.viewMatrix);
    clouds.cameraPos   = glm::vec3(_Uniforms.cameraPosition);
    clouds.lightDir    = glm::normalize(-glm::vec3(_Uniforms.dirLightPos));
    clouds.time        = std::chrono::duration<float>(std::chrono::steady_clock::now() - _StartTime).count();
    clouds.frameCount  = _FrameCount;
    _RenderGraph->AddPass(
        "Cloud Pass",
        [&](RGPass& pass)
        {
            pass.Writes     = { cloudColor, cloudTransmittance };
            pass.RecordFunc = [this, clouds](VkCommandBuffer cmd) { _CloudPass->Record(cmd, clouds); };
        });

    const ForwardScenePass::Outputs scene = _ScenePass->AddToGraph(*_RenderGraph, *_Scene, uniformOffset, _Uniforms.viewMatrix, shadows);

    RGResource* bloomOutput =
        _RenderGraph->CreateTexture("bloom output", _BloomPass->GetPostProcessedImage()->GetVKImage(), VK_FORMAT_R16G16B16A16_SFLOAT, extent.width, extent.height, true);
    _RenderGraph->AddPass(
        "Bloom",
        [&](RGPass& pass)
        {
            pass.Reads      = { scene.Color, cloudColor };
            pass.Writes     = { bloomOutput };
            pass.RecordFunc = [this](VkCommandBuffer cmd) { _BloomPass->ApplyBloom(cmd); };
        });

    // Must agree with the image RenderFrame gave the composite pass (SetSource).
    RGResource* finalImage = bloomOutput;
    if (_DepthOfField->IsEnabled())
    {
        finalImage = _DepthOfField->AddToGraph(*_RenderGraph, bloomOutput, scene.Depth, _Camera->GetNearClip(), _Camera->GetFarClip());
    }

    RGResource* swapchainImage = _RenderGraph->CreateTexture(
        "Swapchain Image", _Swapchain->GetImages()[_CurrentSwapchainImageIndex], _Context.GetSurface()->GetVKSurfaceFormat().format, extent.width, extent.height, true);
    _Composite->AddToGraph(*_RenderGraph, finalImage, swapchainImage, _SwapchainFramebuffers[_CurrentSwapchainImageIndex]);
}

void VulkanForwardRenderer::Cleanup()
{
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());

    // Pass resources before the pool their sets came from. (Materials, and the pipelines behind them, live on in the
    // scene's objects until the scene goes.)
    _Composite.reset();
    _DepthOfField.reset();
    _BloomPass.reset();
    _CloudPass.reset();
    _ScenePass.reset();
    _ShadowPass.reset();
    _FrameUniforms.reset();
    _RenderGraph.reset();
    _DescriptorPool.reset();

    // Command buffers + ImGui
    VulkanRendererBase::Cleanup();
}

Ref<Material> VulkanForwardRenderer::GetPBRMaterial() const
{
    return _ScenePass->GetPBRMaterial();
}

Ref<Material> VulkanForwardRenderer::GetEmissiveMaterial() const
{
    return _ScenePass->GetEmissiveMaterial();
}

Ref<Material> VulkanForwardRenderer::GetSkyboxMaterial() const
{
    return _ScenePass->GetSkyboxMaterial();
}

Ref<Material> VulkanForwardRenderer::GetCubeMaterial() const
{
    return _ScenePass->GetCubeMaterial();
}

Ref<ParticleSystem> VulkanForwardRenderer::CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture)
{
    return _ScenePass->CreateParticleSystem(InSpecs, InTexture);
}
