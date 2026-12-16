#pragma once
#include "Renderer.h"
#include "Renderer/Raster/FrameUniforms.h"

#include <chrono>

class BloomPass;
class CloudPass;
class CompositePass;
class DepthOfFieldPass;
class DescriptorPool;
class ForwardScenePass;
class Image;
class Material;
class ParticleSystem;
class RenderGraph;
class ShadowPass;
struct ParticleSpecs;

// -------------------------------------------------------------------------------------------------
// VulkanForwardRenderer
// -------------------------------------------------------------------------------------------------
// The rasterizer. Every frame it fills the global uniforms, then builds a render graph out of its passes:
//
//   shadows -> clouds -> HDR scene -> bloom -> depth of field (if on) -> composite + ImGui (swapchain)
//
// The passes (Renderer/Raster/) own their GPU resources; this class owns the passes and connects their outputs.
// What the scene does each frame (animation, gameplay, object UI) is the app's job: see Engine::SetUpdateCallback.
// -------------------------------------------------------------------------------------------------
class VulkanForwardRenderer : public VulkanRendererBase
{
   public:
    VulkanForwardRenderer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);
    ~VulkanForwardRenderer() override;

    RendererType GetType() const final
    {
        return RendererType::Rasterizer;
    }

    // RendererInterface overrides
    void Init() override;
    void RenderFrame(float InDeltaTime) override;
    void Cleanup() override;
    void SetScene(const Ref<Scene>& InScene) override;
    //  ~RendererInterface overrides

    // Material access
    Ref<Material> GetPBRMaterial() const;
    Ref<Material> GetEmissiveMaterial() const;
    Ref<Material> GetSkyboxMaterial() const;
    Ref<Material> GetCubeMaterial() const;

    // Particle creation
    Ref<ParticleSystem> CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture);

   protected:
    void OnResize() override;

   private:
    // Bloom and depth of field size their images from the scene colour target, so they're rebuilt with it.
    void ConnectPostProcessing();
    void DrawSettingsPanel();
    void UpdateFrameUniforms(uint32_t InFrame);
    void BuildGraph(uint32_t InFrame);

    // Shared by the passes' descriptor sets and the particle systems'.
    Ref<DescriptorPool> _DescriptorPool;

    GlobalUniforms             _Uniforms{}; // this frame's, filled by UpdateFrameUniforms
    Unique<FrameUniformBuffer> _FrameUniforms;

    Unique<ShadowPass>       _ShadowPass;
    Unique<ForwardScenePass> _ScenePass;
    Ref<CloudPass>           _CloudPass;
    Ref<BloomPass>           _BloomPass;
    Unique<DepthOfFieldPass> _DepthOfField;
    Unique<CompositePass>    _Composite;

    Unique<RenderGraph> _Graph;
    bool                _GraphCompiled = false; // the graph is sorted (and its order printed) on the first frame only

    std::chrono::steady_clock::time_point _StartTime; // the clouds animate with the time since
    int                                   _FrameCount = 0;
};
