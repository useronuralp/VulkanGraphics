#pragma once
#include "RayTracingContext.h"
#include "Renderer.h"

#include <cstddef>
#include <vulkan/vulkan.h>

class AccelerationStructure;
class Buffer;
class ComputePipeline;
class DescriptorPool;
class DescriptorSetLayout;
class Image;
class Pipeline;
class RayTracingPipeline;

// -------------------------------------------------------------------------------------------------
// VulkanPathTracer
// -------------------------------------------------------------------------------------------------
// Frame structure (one command buffer):
//
//   [Trace pass]   writes linear HDR radiance into _OutputImage (RGBA32F storage image, GENERAL layout),
//        |         1 sample per pixel per frame, blended into the running average already in the image.
//        |         Which pass runs depends on the ImGui "View":
//        |           Cornell box: compute reference path tracer over an analytic box (ptCornell.comp)
//        |           Scene views: vkCmdTraceRaysKHR against the scene's TLAS (ptScene.rgen/.rmiss/.rchit),
//        |                        showing debug colours (mesh IDs / normals) for now
//        |  barrier: trace writes -> fragment shader reads  (read-after-write)
//        v
//   [Display pass] swapchain render pass: fullscreen triangle reads _OutputImage, applies
//                  exposure + tonemap + sRGB encode, then ImGui draws on top.
//
// Acceleration structures are built once in SetScene: one BLAS per unique Model, one TLAS over the scene's
// mesh objects. Swapchain acquire / submit / present / resize are inherited from VulkanRendererBase.
// -------------------------------------------------------------------------------------------------
class VulkanPathTracer : public VulkanRendererBase
{
   public:
    VulkanPathTracer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera);

    // RendererInterface
    void Init() override;
    void RenderFrame(float InDeltaTime) override;
    void Cleanup() override;
    void SetScene(const Ref<Scene>& InScene) override;

    RendererType GetType() const final
    {
        return RendererType::PathTracer;
    }

   protected:
    void OnResize() override;

   private:
    // What the trace pass renders. The value is pushed to ptScene.rgen as viewMode.
    enum class ViewMode : uint32_t
    {
        CornellReference = 0, // compute path tracer, analytic Cornell box
        SceneMeshIds     = 1, // hardware RT: a flat colour per mesh (checks BLAS geometry offsets)
        SceneNormals     = 2, // hardware RT: geometric normals (checks vertex fetch + instance transforms)
    };

    struct DisplayPushConstants
    {
        float    Exposure   = 1.0f;
        uint32_t Tonemapper = 1; // 0 = none (clamp), 1 = ACES fitted
        uint32_t EncodeSRGB = 1; // 1 if the swapchain format is UNORM and the shader must apply the sRGB curve
        uint32_t Padding    = 0;
    };
    static_assert(sizeof(DisplayPushConstants) == 16, "Must match the push_constant block in ptDisplay.frag");

    // Re-pushed every frame. Push constants rather than a uniform buffer: 96 bytes fits in the 128 the spec
    // guarantees, and they're recorded into the command buffer, so there's no buffer to create, no
    // per-frame-in-flight copies and nothing to synchronise.
    // Shared by both trace passes. Layout must match ptCornell.comp and ptScene.rgen
    // (std430: mat4 @0, vec2 @64, then uints @72, 76, 80, 84).
    struct TracePushConstants
    {
        glm::mat4 CameraToWorld{ 1.0f }; // inverse(view): column 3 = camera position, upper 3x3 = camera axes
        glm::vec2 TanHalfFov{ 0.0f };    // half-extent of the image plane at distance 1 (x = horizontal, y = vertical)
        uint32_t  FrameIndex  = 0;       // seeds the RNG; never resets, so every frame draws fresh random numbers
        uint32_t  SampleCount = 0;       // samples already averaged into the image; 0 = overwrite
        uint32_t  MaxBounces  = 0;       // scattering events per path (Cornell only for now)
        uint32_t  ViewMode    = 0;       // ViewMode (scene pass only; ptCornell.comp calls this padding0)
        uint32_t  Padding[2]{};
    };
    static_assert(sizeof(TracePushConstants) == 96, "Must match the push_constant blocks in ptCornell.comp / ptScene.rgen");
    static_assert(offsetof(TracePushConstants, TanHalfFov) == 64 && offsetof(TracePushConstants, FrameIndex) == 72 &&
                      offsetof(TracePushConstants, SampleCount) == 76 && offsetof(TracePushConstants, MaxBounces) == 80 &&
                      offsetof(TracePushConstants, ViewMode) == 84,
                  "Must match the push_constant blocks in ptCornell.comp / ptScene.rgen");

    void CreateOutputImage();
    void CreateDescriptorSets();
    void UpdateOutputDescriptors();
    void UpdateSceneDescriptors();
    void CreateTracePasses();
    void CreateDisplayPipeline();

    void BuildAccelerationStructures();

    void RecordTracePass(VkCommandBuffer InCmd);
    void RecordDisplayPass(VkCommandBuffer InCmd);
    void DrawImGuiPanel();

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
    VkExtent2D _OutputExtent{};
    bool       _OutputNeedsLayoutInit = true; // first use: UNDEFINED -> GENERAL

    Ref<DescriptorPool> _DescriptorPool;

    // Output set: _OutputImage alone, for the Cornell compute pass (writes) and the display pass (reads).
    Ref<DescriptorSetLayout> _OutputSetLayout;
    VkDescriptorSet          _OutputSet = VK_NULL_HANDLE;

    // Scene set, for the RT pass: the same output image, plus the TLAS rays are traced against and the
    // per-mesh geometry table the closest-hit shader reads vertices through.
    Ref<DescriptorSetLayout> _SceneSetLayout;
    VkDescriptorSet          _SceneSet = VK_NULL_HANDLE;

    // Trace passes
    Unique<ComputePipeline>    _CornellPass;
    Unique<RayTracingPipeline> _ScenePass;
    ViewMode                   _ViewMode = ViewMode::SceneMeshIds;

    // Scene acceleration structures, rebuilt by SetScene. _BLASes: one per unique Model. _GeometryTable: one
    // GeometryRecord per BLAS geometry (= per mesh), see AccelerationStructure.h.
    std::vector<Unique<AccelerationStructure>> _BLASes;
    Unique<AccelerationStructure>              _TLAS;
    Unique<Buffer>                             _GeometryTable;
    uint32_t                                   _InstanceCount = 0;
    uint32_t                                   _GeometryCount = 0;

    // Display pass
    Ref<Pipeline>        _DisplayPipeline;
    DisplayPushConstants _DisplayParams;

    // Accumulation. _AccumulatedFrames = samples per pixel in the image right now (1 per frame); reset whenever
    // what the camera sees changes. _FrameIndex only ever counts up: it seeds the RNG, and reusing seeds after
    // a reset would replay the same noise.
    uint32_t  _AccumulatedFrames = 0;
    uint32_t  _FrameIndex        = 0;
    glm::mat4 _LastViewProjection{ 0.0f };

    // Scattering events per path, editable in ImGui. 0 = only emitters visible, 1 = direct lighting,
    // 2+ = indirect (the red/green colour bleeding). 8 is plenty for a diffuse Cornell box.
    int _MaxBounces = 8;
};
