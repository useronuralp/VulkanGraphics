#pragma once
#include "Renderer/MaterialTextureTable.h"
#include "ShadowPass.h"
#include "core.h"

#include <vulkan/vulkan.h>

class DescriptorPool;
class DescriptorSetLayout;
class FrameUniformBuffer;
class Framebuffer;
class Image;
class Material;
class ParticleSystem;
class Pipeline;
class RenderGraph;
class RenderPass;
class Scene;
class StaticMeshObject;
class VulkanContext;
struct ParticleSpecs;
struct RGResource;

// -------------------------------------------------------------------------------------------------
// ForwardScenePass
// -------------------------------------------------------------------------------------------------
// Draws the scene into an HDR colour + depth target, in this order: skybox, debug objects, PBR objects (lit, with the
// shadow maps), emissive objects, particles. Owns everything those draws need: the pipelines (one per kind of object,
// exposed to the app as materials), their descriptor sets, the bindless PBR texture array and the samplers.
//
// Which pipeline draws an object depends on which Scene list it's in; SetScene ENSUREs that each object's material is
// that pipeline's and that its model has the vertex layout the pipeline reads.
// -------------------------------------------------------------------------------------------------
class ForwardScenePass
{
   public:
    ForwardScenePass(VulkanContext& InContext, const Ref<DescriptorPool>& InPool, const FrameUniformBuffer& InUniforms, const ShadowPass& InShadows);
    ~ForwardScenePass();

    // Builds the bindless material texture array from the scene's PBR objects and points the skybox set at the scene's
    // cubemap. The GPU must be idle (the sets are rewritten).
    void SetScene(Scene& InScene);

    // Recreates the colour and depth targets at the new surface size.
    void OnResize();

    struct Outputs
    {
        RGResource* Color = nullptr;
        RGResource* Depth = nullptr;
    };
    // InView: the camera's view matrix (the skybox uses it without the translation).
    Outputs AddToGraph(RenderGraph& InGraph, Scene& InScene, uint32_t InUniformOffset, const glm::mat4& InView, const ShadowPass::Outputs& InShadows);

    Ref<Material> GetPBRMaterial() const;
    Ref<Material> GetEmissiveMaterial() const;
    Ref<Material> GetSkyboxMaterial() const;
    Ref<Material> GetCubeMaterial() const;

    Ref<ParticleSystem> CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture);

    const Ref<Image>& GetColorImage() const;
    const Ref<Image>& GetDepthImage() const;

   private:
    void CreateRenderPass();
    void CreateTargets();
    void CreateSamplers();
    void CreateDescriptorSets(const FrameUniformBuffer& InUniforms, const ShadowPass& InShadows);
    void CreatePipelines();

    void Record(VkCommandBuffer InCmd, Scene& InScene, uint32_t InUniformOffset, const glm::mat4& InView);
    void DrawSkybox(VkCommandBuffer InCmd, StaticMeshObject& InSkybox, uint32_t InUniformOffset, const glm::mat4& InView);
    void DrawUnlit(VkCommandBuffer InCmd, const std::vector<Ref<StaticMeshObject>>& InObjects, const Material& InMaterial, uint32_t InUniformOffset);
    void DrawPBR(VkCommandBuffer InCmd, const std::vector<Ref<StaticMeshObject>>& InObjects, uint32_t InUniformOffset);
    void DrawParticles(VkCommandBuffer InCmd, Scene& InScene, uint32_t InUniformOffset);

    VulkanContext&      _Context;
    Ref<DescriptorPool> _Pool; // the particle systems allocate their sets from it too
    VkBuffer            _UniformBuffer = VK_NULL_HANDLE;

    Unique<RenderPass> _RenderPass;
    Ref<Image>         _ColorImage;
    Ref<Image>         _DepthImage;
    Ref<Framebuffer>   _Framebuffer;

    // PBR: global uniforms, the bindless material textures, the shadow maps. Its own pool, sized for the texture array.
    static constexpr uint32_t kMaxMaterialTextures = 1024;
    Ref<DescriptorSetLayout>  _PBRLayout;
    Ref<DescriptorPool>       _PBRPool;
    VkDescriptorSet           _PBRSet = VK_NULL_HANDLE;
    MaterialTextureTable      _MaterialTextures{ kMaxMaterialTextures };

    // Skybox: view-projection uniforms + the cubemap.
    Ref<DescriptorSetLayout> _SkyboxLayout;
    VkDescriptorSet          _SkyboxSet = VK_NULL_HANDLE;

    // Debug cubes and emissive objects (same shaders): view-projection uniforms only.
    Ref<DescriptorSetLayout> _UnlitLayout;
    VkDescriptorSet          _UnlitSet = VK_NULL_HANDLE;

    // Particles: uniforms + texture. Each particle system has its own set (CreateParticleSystem).
    Ref<DescriptorSetLayout> _ParticleLayout;

    Ref<Pipeline> _PBRPipeline;
    Ref<Pipeline> _SkyboxPipeline;
    Ref<Pipeline> _CubePipeline;
    Ref<Pipeline> _EmissivePipeline;
    Ref<Pipeline> _ParticlePipeline;

    Ref<Material> _PBRMaterial;
    Ref<Material> _EmissiveMaterial;
    Ref<Material> _SkyboxMaterial;
    Ref<Material> _CubeMaterial;

    VkSampler _MaterialSampler  = VK_NULL_HANDLE; // every PBR material texture
    VkSampler _ShadowMapSampler = VK_NULL_HANDLE; // the directional shadow map
    VkSampler _CubemapSampler   = VK_NULL_HANDLE; // the point shadow cubemaps and the skybox
};
