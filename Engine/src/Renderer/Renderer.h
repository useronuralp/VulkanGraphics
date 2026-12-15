#pragma once

#include "RendererType.h"
#include "core.h"

#include <chrono>
#include <imgui_impl_vulkan.h>
#include <random>
#include <unordered_map>

class CloudPass;
class RenderPass;
class VulkanContext;
class Swapchain;
class Pipeline;
class Framebuffer;
class Camera;
class Image;
class Model;
class Mesh;
class ParticleSystem;
class DescriptorSetLayout;
class Bloom;
class DescriptorPool;
class Material;
class Scene;
class RenderGraph;
struct ParticleSpecs;
struct DeviceRequirements;
enum LoadingFlags;

#define MAX_POINT_LIGHT_COUNT 10
#define SHADOW_DIM            10000
#define POINT_SHADOW_DIM      1000

class RendererInterface
{
   public:
    virtual ~RendererInterface()                           = default;

    virtual void Init()                                    = 0;
    virtual bool BeginFrame()                              = 0;
    virtual void RenderFrame(float DeltaTime)              = 0;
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
// raster-specific.) Both VulkanForwardRenderer and VulkanPathTracer build on it.
// -------------------------------------------------------------------------------------------------
class VulkanRendererBase : public RendererInterface
{
   public:
    VulkanRendererBase(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);
    virtual ~VulkanRendererBase() = default;

    // RendererInterface — shared implementations
    bool BeginFrame() override;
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

    float _DeltaTime = 0.0f;
};

class VulkanForwardRenderer : public VulkanRendererBase
{
   public:
    RendererType GetType() const final
    {
        return RendererType::Rasterizer;
    }

    bool pointLightShadows  = true;
    bool showDOFFocus       = false;
    bool enableDepthOfField = true; // what the ImGui checkbox asks for

    // What finalPassDescriptorSet actually samples right now: true = the DoF (bokeh) output, false = the bloom
    // output. ApplyDepthOfFieldSetting brings it in line with enableDepthOfField at the start of a frame.
    bool _DepthOfFieldWired = true;

    std::random_device               rd; // obtain a random number from hardware
    std::mt19937                     gen; // seed the generator
    std::uniform_real_distribution<> distr;

    float timer                = 0.0f;
    float directionalNearPlane = 1.0f;
    float directionalFarPlane  = 100.0f;
    float pointNearPlane       = 0.0001f;
    float pointFarPlane        = 100.0f;
    int   frameCount           = 0;

    struct GlobalParametersUBO
    {
        // The alignment in a struct equals to the largest base alignemnt of any
        // of its members. In this case all of the members need to be aligned to
        // a vec4 format.
        glm::mat4 viewMatrix;
        glm::mat4 projMatrix;
        glm::mat4 directionalLightMVP;
        glm::vec4 dirLightPos;
        glm::vec4 cameraPosition;
        glm::vec4 viewportDimension;
        glm::vec4 pointLightPositions[MAX_POINT_LIGHT_COUNT];
        glm::vec4 pointLightIntensities[MAX_POINT_LIGHT_COUNT];
        glm::vec4 pointLightColors[MAX_POINT_LIGHT_COUNT];
        glm::vec4 enablePointLightShadows = glm::vec4(1.0f);
        glm::vec4 directionalLightIntensity;
        glm::mat4 shadowMatrices[MAX_POINT_LIGHT_COUNT][6];
        glm::vec4 pointFarPlane;
        glm::vec4 pointLightCount;
        // padding
        float padding[12];
        // padding
        glm::vec4 DOFFramebufferSize;
        glm::vec4 cameraNearPlane;
        glm::vec4 cameraFarPlane;
        glm::vec4 showDOFFocus;
        glm::vec4 focalDepth;
        glm::vec4 focalLength;
        glm::vec4 fstop;
    };

    // todo: couple with render passes.
    //  Attachments. Each framebuffer can have multiple attachments.
    Ref<Image>              directionalShadowMapImage;
    Ref<Image>              HDRColorImage;
    Ref<Image>              HDRDepthImage;
    Ref<Image>              particleTexture;
    Ref<Image>              worleyNoiseTexture;
    Ref<Image>              dustTexture;
    Ref<Image>              fireTexture;
    std::vector<Ref<Image>> pointShadowMaps;

    // Descriptor Set Layouts
    Ref<DescriptorSetLayout> swapchainLayout;
    Ref<DescriptorSetLayout> emissiveLayout;
    Ref<DescriptorSetLayout> PBRLayout;
    Ref<DescriptorSetLayout> shadowLayout;
    Ref<DescriptorSetLayout> skyboxLayout;
    Ref<DescriptorSetLayout> cubeLayout;
    Ref<DescriptorSetLayout> particleSystemLayout;

    // Experimental
    Ref<Image>            bokehPassImage;
    VkRenderPassBeginInfo bokehPassBeginInfo;
    Unique<RenderPass>    bokehRenderPass;
    Ref<Framebuffer>      bokehPassFramebuffer;
    Ref<Pipeline>         bokehPassPipeline;

    VkRenderPassBeginInfo    bokehRenderPassBeginInfo;
    VkSampler                bokehPassSceneSampler;
    VkSampler                bokehPassDepthSampler;
    VkDescriptorSet          bokehDescriptorSet;
    Ref<DescriptorSetLayout> bokehPassLayout;

    // Pipelines
    Ref<Pipeline> EmissiveObjectPipeline;
    Ref<Pipeline> finalPassPipeline;
    Ref<Pipeline> pipeline;
    Ref<Pipeline> pointShadowPassPipeline;
    Ref<Pipeline> shadowPassPipeline;
    Ref<Pipeline> skyboxPipeline;
    Ref<Pipeline> cubePipeline;
    Ref<Pipeline> particleSystemPipeline;

    float lightFlickerRate      = 0.07f;
    float aniamtionRate         = 0.013888888f;
    int   currentAnimationFrame = 0;

    GlobalParametersUBO globalParametersUBO;
    VkBuffer            globalParametersUBOBuffer;
    VkDeviceMemory      globalParametersUBOBufferMemory;
    void*               mappedGlobalParametersModelUBOBuffer;

    Ref<Material> pbrMaterial;
    Ref<Material> emissiveMaterial;
    Ref<Material> skyboxMaterial;
    Ref<Material> cubeMaterial;

    // Others
    Ref<Bloom>      bloomAgent;
    VkSampler       finalPassSampler;
    VkDescriptorSet finalPassDescriptorSet;
    VkDescriptorSet shadowDescriptorSet;
    VkDescriptorSet PBRDescriptorSet;
    VkDescriptorSet emissiveDescriptorSet;
    VkDescriptorSet skyboxDescriptorSet;
    VkDescriptorSet cubeDescriptorSet;

    glm::mat4 directionalLightProjectionMatrix = glm::perspective(glm::radians(45.0f), 1.0f, directionalNearPlane, directionalFarPlane);
    glm::mat4 pointLightProjectionMatrix       = glm::perspective(glm::radians(90.0f), 1.0f, pointNearPlane, pointFarPlane);

   private:
    // Framebuffer creations.
    void CreateHDRFramebuffer();
    void CreateBokehFramebuffer();

    // Pipeline creations.
    void SetupPBRPipeline();
    void SetupFinalPassPipeline();
    void SetupShadowPassPipeline();
    void SetupPointShadowPassPipeline();
    void SetupBokehPassPipeline();
    void SetupSkyboxPipeline();
    void SetupCubePipeline();
    void SetupParticleSystemPipeline();
    void SetupEmissiveObjectPipeline();

    // Render pass creations.
    void CreateBokehRenderPass();
    void CreateHDRRenderPass();
    void CreateShadowRenderPass();
    void CreatePointShadowRenderPass();

    // Specific funcs.
    void ApplyDepthOfFieldSetting();
    void EnableDepthOfField();
    void DisableDepthOfField();
    void SyncLightsToUBO();

    void CreateDescriptorSetLayouts();
    void AllocateDescriptorSets();
    void WriteDescriptorSets();
    void CreatePBRSamplers();
    void WritePBRMaterialTextures();

   public:
    VulkanForwardRenderer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);

    // RendererInterface overrides
    void Init() override;
    void RenderFrame(const float InDeltaTime) override;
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
    Unique<RenderPass> _PointShadowRenderPass;
    Unique<RenderPass> _HDRRenderPass;
    Unique<RenderPass> _ShadowMapRenderPass;

    Ref<Framebuffer>              _DirectionalShadowMapFramebuffer;
    Ref<Framebuffer>              _HDRFramebuffer;
    std::vector<Ref<Framebuffer>> _PointShadowMapFramebuffers;

    Ref<CloudPass> _CloudPass;

    // Descriptor Pools
    Ref<DescriptorPool>                   pool;
    std::chrono::steady_clock::time_point startTime;

    // Holds only PBRDescriptorSet: its bindless texture array needs far more image descriptors than `pool` has.
    Ref<DescriptorPool> _PBRDescriptorPool;

    // Bindless PBR material textures (PBRDescriptorSet binding 1): every distinct texture of the scene's mesh objects,
    // once. Each mesh pushes the indices of its own three as fragment push constants. Filled in SetScene.
    static constexpr uint32_t kMaxPBRTextures = 1024;
    struct PBRTextureIndices
    {
        uint32_t Albedo;
        uint32_t Normal;
        uint32_t RoughnessMetallic;
    };
    std::vector<Ref<Image>>                            _PBRTextures;
    std::unordered_map<const Mesh*, PBRTextureIndices> _PBRTextureIndices;

    // Shared by every PBR draw. Created once in Init.
    VkSampler _PBRTextureSampler     = VK_NULL_HANDLE;
    VkSampler _ShadowMapSampler      = VK_NULL_HANDLE;
    VkSampler _PointShadowMapSampler = VK_NULL_HANDLE;

    Unique<RenderGraph> _Graph;

    int _FrameCount = 0;
};
