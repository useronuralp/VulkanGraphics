#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class DescriptorPool;
class DescriptorSetLayout;
class FrameUniformBuffer;
class Framebuffer;
class Image;
class Pipeline;
class RenderGraph;
class RenderPass;
class Scene;
class VulkanContext;
struct GlobalUniforms;
struct RGResource;

// -------------------------------------------------------------------------------------------------
// ShadowPass
// -------------------------------------------------------------------------------------------------
// Renders the shadow maps the PBR shader reads: a depth map seen from the directional light, and a depth cubemap
// around each point light (all six faces in one pass: a geometry shader sends every triangle to each face). Only the
// scene's shadow casters are drawn into them.
// -------------------------------------------------------------------------------------------------
class ShadowPass
{
   public:
    static constexpr uint32_t kDirectionalMapSize = 10000;
    static constexpr uint32_t kPointMapSize       = 1000;

    ShadowPass(VulkanContext& InContext, const DescriptorPool& InPool, const FrameUniformBuffer& InUniforms);
    ~ShadowPass();

    // ENSUREs every shadow caster has a model with the vertex layout the shadow pipelines read.
    void CheckScene(Scene& InScene) const;

    // This frame's shadow uniforms: the lights' view-projection matrices and the point shadow switch.
    void WriteUniforms(Scene& InScene, GlobalUniforms& OutUniforms) const;

    struct Outputs
    {
        RGResource*              DirectionalMap = nullptr;
        std::vector<RGResource*> PointMaps; // empty while point light shadows are off
    };
    // InUniformOffset: this frame's dynamic offset into the frame uniform buffer.
    Outputs AddToGraph(RenderGraph& InGraph, Scene& InScene, uint32_t InUniformOffset);

    void DrawImGui();

    const Ref<Image>&              GetDirectionalMap() const;
    const std::vector<Ref<Image>>& GetPointMaps() const;

   private:
    void CreateRenderPasses();
    void CreatePipelines();

    VulkanContext& _Context;

    Ref<Image>         _DirectionalMap;
    Unique<RenderPass> _DirectionalRenderPass;
    Ref<Framebuffer>   _DirectionalFramebuffer;
    Ref<Pipeline>      _DirectionalPipeline;

    // One cubemap per light the PBR shader can shade (kMaxShadowedPointLights).
    std::vector<Ref<Image>>       _PointMaps;
    Unique<RenderPass>            _PointRenderPass;
    std::vector<Ref<Framebuffer>> _PointFramebuffers;
    Ref<Pipeline>                 _PointPipeline;

    // Both pipelines read the global uniforms (binding 0) through this one set.
    Ref<DescriptorSetLayout> _SetLayout;
    VkDescriptorSet          _Set = VK_NULL_HANDLE;

    // The lights' projections. The directional light is treated as a spotlight looking at the origin.
    static constexpr float kDirectionalNearPlane = 1.0f;
    static constexpr float kDirectionalFarPlane  = 100.0f;
    static constexpr float kPointNearPlane       = 0.0001f;
    static constexpr float kPointFarPlane        = 100.0f; // pointShadowPass.frag stores depth as distance / this
    const glm::mat4        _DirectionalProjection;
    const glm::mat4        _PointProjection;

    // ImGui. The directional shadow map is always rendered.
    bool _PointLightShadows = true;
};
