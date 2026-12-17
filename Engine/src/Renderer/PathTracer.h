#pragma once
#include "MaterialTextureTable.h"
#include "RayTracingContext.h"
#include "Renderer.h"

#include <cstddef>
#include <vulkan/vulkan.h>

class AccelerationStructure;
class Buffer;
class ComputePipeline;
class DescriptorPool;
class DescriptorSetLayout;
class EmissiveLights;
class Image;
class PathTracerBloom;
class Pipeline;
class RayTracingPipeline;
class StaticMeshObject;
class TopLevelAccelerationStructure;

// -------------------------------------------------------------------------------------------------
// VulkanPathTracer
// -------------------------------------------------------------------------------------------------
// Frame structure (one command buffer):
//
//   [TLAS rebuild]  only when an object moved, was rescaled or rotated since the last frame
//        v
//   [Trace pass]    writes linear HDR radiance into _OutputImage (RGBA32F storage image, GENERAL layout),
//        |          1 sample per pixel per frame, blended into the running average already in the image.
//        |          Which pass runs depends on the ImGui "View":
//        |            Cornell box: compute reference path tracer over an analytic box (ptCornell.comp)
//        |            Scene views: vkCmdTraceRaysKHR against the scene's TLAS (ptScene.rgen + miss/hit shaders):
//        |                         the path tracer (sky, sun, emitters, glTF materials), or debug views
//        |          The path tracer also writes what the camera sees of emissive surfaces into _EmissionImage.
//        v
//   [Bloom]         path traced view only: blurs _EmissionImage (PathTracerBloom, compute)
//        v
//   [Display pass]  swapchain render pass: fullscreen triangle reads _OutputImage, adds the bloom, applies
//                   exposure + tonemap + sRGB encode, then ImGui draws on top.
//
// BLASes are built once in SetScene (one per unique Model). The TLAS covers the scene's mesh objects and emissive
// objects, and is rebuilt in-frame when they move. Swapchain acquire / submit / present / resize are inherited
// from VulkanRendererBase.
// -------------------------------------------------------------------------------------------------
class VulkanPathTracer : public VulkanRendererBase
{
   public:
    VulkanPathTracer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);

    // RendererInterface
    void Init() override;
    void RenderFrame() override;
    void Update(float InDeltaTime) override;
    void Cleanup() override;
    void SetScene(const Ref<Scene>& InScene) override;

    RendererType GetType() const final
    {
        return RendererType::PathTracer;
    }

   protected:
    void OnResize() override;

   private:
    // What the trace pass renders. The value is pushed to ptScene.rgen as viewMode (constants must match there).
    enum class ViewMode : uint32_t
    {
        CornellReference       = 0, // compute path tracer, analytic Cornell box
        ScenePathTraced        = 1, // hardware RT: the path tracer (sky + sun + emitters, glTF materials)
        SceneBaseColor         = 2, // hardware RT debug: material base colour (textures + bindless indexing)
        SceneShadingNormals    = 3, // hardware RT debug: interpolated + normal-mapped normals
        SceneGeometricNormals  = 4, // hardware RT debug: true triangle normals (vertex fetch + instance transforms)
        SceneRoughnessMetallic = 5, // hardware RT debug: roughness in green, metallic in blue
        SceneMeshIds           = 6, // hardware RT debug: a flat colour per mesh (checks BLAS geometry offsets)
    };

    struct DisplayPushConstants
    {
        float    Exposure       = 1.0f;
        uint32_t Tonemapper     = 1;    // 0 = none (clamp), 1 = ACES fitted
        uint32_t EncodeSRGB     = 1;    // 1 if the swapchain format is UNORM and the shader must apply the sRGB curve
        float    BloomIntensity = 0.0f; // set per frame: 0 outside the path traced view
    };
    static_assert(sizeof(DisplayPushConstants) == 16, "Must match the push_constant block in ptDisplay.frag");

    // Re-pushed every frame. Push constants rather than a uniform buffer: they're recorded into the command buffer,
    // so there's no buffer to create, no per-frame-in-flight copies and nothing to synchronise. 176 bytes is over
    // the 128 the spec guarantees, so Init checks the GPU's maxPushConstantsSize (256 on current desktop GPUs).
    // Shared by both trace passes. Layout must match ptSceneParams.glsl (std430, offsets in the comments);
    // ptCornell.comp declares only the first 96 bytes (it calls ViewMode..FireflyClamp padding0..2).
    struct TracePushConstants
    {
        glm::mat4 CameraToWorld{ 1.0f };       // @0   inverse(view): column 3 = camera position, upper 3x3 = camera axes
        glm::vec2 TanHalfFov{ 0.0f };          // @64  half-extent of the image plane at distance 1 (x = horizontal, y = vertical)
        uint32_t  FrameIndex   = 0;            // @72  seeds the RNG; never resets, so every frame draws fresh random numbers
        uint32_t  SampleCount  = 0;            // @76  samples already averaged into the image; 0 = overwrite
        uint32_t  MaxBounces   = 0;            // @80  scattering events per path
        uint32_t  ViewMode     = 0;            // @84  ViewMode
        float     SkyIntensity = 1.0f;         // @88  multiplier on the analytic sky
        float     FireflyClamp = 0.0f;         // @92  max luminance of one path; 0 = off
        glm::vec4 SunDirection{ 0.0f };        // @96  xyz towards the sun, w = cos(angular radius)
        glm::vec4 SunIrradiance{ 0.0f };       // @112 rgb = colour * intensity (0 = no sun), w = disc solid angle (sr, 0 = point)
        float     IndirectMinRoughness = 0.0f; // @128 path regularisation: roughness floor after the first bounce, 0 = off
        uint32_t  Padding[3]{};                // @132
        VkDeviceAddress InstanceRecords       = 0; // @144 EmissiveLights tables: this frame's InstanceRecords,
        VkDeviceAddress EmissiveInstances     = 0; // @152 this frame's EmissiveInstanceRecords,
        VkDeviceAddress EmissiveTriangles     = 0; // @160 and the static EmissiveTriangleRecords
        uint32_t        EmissiveInstanceCount = 0; // @168 0 = nothing emits: skip emitter sampling
        uint32_t        Padding2              = 0; // @172
    };
    static_assert(sizeof(TracePushConstants) == 176, "Must match the push_constant block in ptSceneParams.glsl");
    static_assert(offsetof(TracePushConstants, TanHalfFov) == 64 && offsetof(TracePushConstants, FrameIndex) == 72 &&
                      offsetof(TracePushConstants, SampleCount) == 76 && offsetof(TracePushConstants, MaxBounces) == 80 &&
                      offsetof(TracePushConstants, ViewMode) == 84 && offsetof(TracePushConstants, SkyIntensity) == 88 &&
                      offsetof(TracePushConstants, SunDirection) == 96 && offsetof(TracePushConstants, SunIrradiance) == 112 &&
                      offsetof(TracePushConstants, InstanceRecords) == 144 && offsetof(TracePushConstants, EmissiveInstanceCount) == 168,
                  "Must match the push_constant blocks in ptCornell.comp / ptSceneParams.glsl");

    // Upper bound on distinct material textures in a scene: the size of the bindless texture array in the scene
    // descriptor set. Only the first N are written (the binding is PARTIALLY_BOUND). Sponza uses ~70.
    static constexpr uint32_t kMaxSceneTextures = 1024;

    // One per TLAS instance, in instance order (= gl_InstanceID): the objects the path tracer traces.
    struct TracedObject
    {
        Ref<StaticMeshObject> Object;
        bool                  IsEmissiveObject = false; // from the scene's emissive list: gets emission controls
        float                 SpinDegreesPerSecond = 0.0f; // ImGui: turn around +Y every frame
        glm::mat4             LastTransform{ 0.0f };      // to notice moves (rebuild the TLAS, restart accumulation)
        glm::vec3             LastEmission{ -1.0f };      // to notice emission edits (restart accumulation)
    };

    void CreateOutputImages();
    void CreateTextureSampler();
    void CreateDescriptorSets();
    void UpdateOutputDescriptors();
    void UpdateSceneDescriptors();
    void CreateTracePasses();
    void CreateDisplayPipeline();

    void BuildAccelerationStructures();
    bool UpdateObjects(float InDeltaTime); // spins objects; true if anything moved or changed emission
    std::vector<VkAccelerationStructureInstanceKHR> MakeInstances();

    void RecordTracePass(VkCommandBuffer InCmd);
    void RecordDisplayPass(VkCommandBuffer InCmd);
    void DrawImGuiPanel();
    void DrawObjectControls();

    void ResetAccumulation();
    bool HasCameraMoved();

   private:
    // RT entry points + hardware limits, set up once in Init(). Private on purpose: helpers that need them
    // (acceleration-structure builds, the RT pipeline) are handed a const& explicitly. Declared first so it
    // outlives everything below that holds a reference to it.
    RayTracingContext _RTContext;

    // Output: linear HDR radiance. RGBA32F because progressive accumulation adds tiny per-frame
    // contributions to a growing average; fp16's 11-bit mantissa stops registering them after a few
    // hundred frames.
    Ref<Image> _OutputImage;
    // What the camera sees of emissive surfaces directly, accumulated the same way: the bloom's input. RGBA16F is
    // enough here (it barely changes between samples) and is guaranteed to support filtered sampling.
    Ref<Image> _EmissionImage;
    VkExtent2D _OutputExtent{};
    bool       _OutputNeedsLayoutInit = true; // first use: UNDEFINED -> GENERAL

    Ref<DescriptorPool> _DescriptorPool;

    // Output set: _OutputImage for the Cornell compute pass (writes) and the display pass (reads), plus the bloom
    // result for the display pass.
    Ref<DescriptorSetLayout> _OutputSetLayout;
    VkDescriptorSet          _OutputSet = VK_NULL_HANDLE;

    // Scene set, for the RT pass: the output and emission images, the TLAS rays are traced against, the per-mesh
    // geometry table the shaders read vertices and materials through, and every material texture (bindless).
    Ref<DescriptorSetLayout> _SceneSetLayout;
    VkDescriptorSet          _SceneSet = VK_NULL_HANDLE;

    // Trace passes
    Unique<ComputePipeline>    _CornellPass;
    Unique<RayTracingPipeline> _ScenePass;
    ViewMode                   _ViewMode = ViewMode::ScenePathTraced;

    // Scene acceleration structures. _BLASes: one per unique Model, built in SetScene. _TLAS: over _TracedObjects,
    // rebuilt in-frame whenever _TLASDirty. _GeometryTable: one GeometryRecord per BLAS geometry (= per mesh).
    std::vector<TracedObject>                  _TracedObjects;
    std::vector<uint32_t>                      _ObjectFirstRecords; // per traced object: its model's first GeometryRecord
    std::vector<VkDeviceAddress>               _ObjectBLASAddresses;
    std::vector<Unique<AccelerationStructure>> _BLASes;
    Unique<TopLevelAccelerationStructure>      _TLAS;
    bool                                       _TLASDirty = true;
    Unique<Buffer>                             _GeometryTable;
    uint32_t                                   _GeometryCount = 0;

    // Emissive light sampling tables (rebuilt with the scene, rewritten per frame).
    Unique<EmissiveLights> _Lights;

    // Every distinct material texture of the scene, in the order of the bindless array (records index into it),
    // and the one sampler all of them are read with.
    MaterialTextureTable _SceneTextures{ kMaxSceneTextures };
    VkSampler            _TextureSampler = VK_NULL_HANDLE;

    // Lighting, editable in ImGui. The sun starts from the scene's directional light (SetScene).
    float     _SkyIntensity          = 1.0f;
    glm::vec3 _SunDirection          = glm::normalize(glm::vec3(-10.0f, 35.0f, -22.0f)); // towards the sun
    glm::vec3 _SunColor              = glm::vec3(1.0f);
    float     _SunIntensity          = 10.0f; // irradiance on a surface facing the sun
    float     _SunAngularDiameterDeg = 0.53f; // the real sun; larger = softer shadow edges
    float     _FireflyClamp          = 0.0f;
    // Roughness floor for every bounce after the first. Shiny surfaces seen *indirectly* reflecting a small bright
    // light (sun -> near-mirror wall -> diffuse floor -> camera) are paths almost no sample finds, so the few that do
    // become fireflies that take forever to average out. Blurring those reflections a little removes them at the
    // cost of some bias; what the camera sees directly keeps its real roughness. 0 = off (unbiased).
    float _IndirectMinRoughness = 0.25f;

    // Bloom (path traced view only). Intensity: how much of the blurred emission is added; radius: how far each
    // upsample step spreads it.
    Unique<PathTracerBloom> _BloomPass;
    float                   _BloomIntensity = 0.05f;
    float                   _BloomRadius    = 1.0f;

    // Display pass
    Ref<Pipeline>        _DisplayPipeline;
    DisplayPushConstants _DisplayParams;

    // Accumulation. _AccumulatedFrames = samples per pixel in the image right now (1 per frame); reset whenever
    // what the camera sees changes. _FrameCount (VulkanRendererBase) only ever counts up: it seeds the RNG, and
    // reusing seeds after a reset would replay the same noise.
    uint32_t  _AccumulatedFrames = 0;
    glm::mat4 _LastViewProjection{ 0.0f };

    // Scattering events per path, editable in ImGui. 0 = only emitters visible, 1 = direct lighting,
    // 2+ = indirect (the red/green colour bleeding). 8 is plenty for a diffuse Cornell box.
    int _MaxBounces = 8;
};
