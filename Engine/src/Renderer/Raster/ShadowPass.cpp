#include "ShadowPass.h"

#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "FrameUniforms.h"
#include "Framebuffer.h"
#include "Image.h"
#include "LightObject.h"
#include "Model.h"
#include "Pipeline.h"
#include "Renderer/RenderPass.h"
#include "Scene.h"
#include "StaticMeshObject.h"
#include "Utils.h"

#include <imgui.h>

namespace
{
// Shadow casters are PBR objects: models with every vertex attribute. The shadow pipelines read only the positions.
const VertexLayout kCasterVertexLayout = VertexLayout::FromFlags(LOAD_ALL);

// Push constants of the point shadow pipeline. The vertex shader reads the model matrix (bytes 0-63), the geometry
// shader which light's matrices to use (64-79), the fragment shader the light's position and far plane (80-111).
struct PointShadowPushConstants
{
    glm::mat4 Model;
    glm::vec4 LightIndex;
    glm::vec4 LightPosition;
    glm::vec4 FarPlane;
};
static_assert(offsetof(PointShadowPushConstants, LightIndex) == 64 && offsetof(PointShadowPushConstants, LightPosition) == 80);
} // namespace

ShadowPass::ShadowPass(VulkanContext& InContext, const DescriptorPool& InPool, const FrameUniformBuffer& InUniforms)
    : _Context(InContext),
      _DirectionalProjection(glm::perspective(glm::radians(45.0f), 1.0f, kDirectionalNearPlane, kDirectionalFarPlane)),
      _PointProjection(glm::perspective(glm::radians(90.0f), 1.0f, kPointNearPlane, kPointFarPlane))
{
    _DirectionalMap = make_s<Image>(
        kDirectionalMapSize, kDirectionalMapSize, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ImageType::DEPTH);

    _PointMaps.resize(kMaxShadowedPointLights);
    for (Ref<Image>& map : _PointMaps)
    {
        map = make_s<Image>(
            kPointMapSize, kPointMapSize, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, ImageType::DEPTH_CUBEMAP);
    }

    CreateRenderPasses();

    _DirectionalFramebuffer = make_s<Framebuffer>(
        _DirectionalRenderPass->GetHandle(), std::vector<VkImageView>{ _DirectionalMap->GetImageView() }, kDirectionalMapSize, kDirectionalMapSize);

    _PointFramebuffers.resize(kMaxShadowedPointLights);
    for (uint32_t i = 0; i < kMaxShadowedPointLights; i++)
    {
        _PointFramebuffers[i] =
            make_s<Framebuffer>(_PointRenderPass->GetHandle(), std::vector<VkImageView>{ _PointMaps[i]->GetImageView() }, kPointMapSize, kPointMapSize, 6);
    }

    _SetLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT },
    });
    _Set = InPool.Allocate(*_SetLayout);
    Utils::UpdateDescriptorSet(_Set, InUniforms.GetVKBuffer(), 0, sizeof(GlobalUniforms), 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);

    CreatePipelines();
}

ShadowPass::~ShadowPass() = default;

void ShadowPass::CreateRenderPasses()
{
    // Depth only. The PBR pass samples the maps afterwards, so they end in a read-only layout, and the dependency makes
    // its fragment shader wait for the depth writes.
    RenderPass::AttachmentInfo depthAttachment{
        VK_FORMAT_D32_SFLOAT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, { 1.0f, 0.0f }
    };

    VkSubpassDependency dep{};
    dep.srcSubpass      = 0;
    dep.dstSubpass      = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask    = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep.srcAccessMask   = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep.dstStageMask    = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.dstAccessMask   = VK_ACCESS_SHADER_READ_BIT;
    dep.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    _DirectionalRenderPass = make_u<RenderPass>(_Context, RenderPass::CreateInfo{ { depthAttachment }, { dep }, true, "Directional Shadow Render Pass" });
    _PointRenderPass       = make_u<RenderPass>(_Context, RenderPass::CreateInfo{ { depthAttachment }, { dep }, true, "Point Light Shadow Render Pass" });
}

void ShadowPass::CreatePipelines()
{
    _DirectionalPipeline = PipelineBuilder(_Context)
                               .SetRenderPass(_DirectionalRenderPass->GetHandle())
                               .SetDescriptorSetLayout(_SetLayout)
                               .SetVertexShader("assets/shaders/shadowPassVERT.spv")
                               .SetDepthBias(1.25f, 0.0f, 1.75f)
                               .SetBlending(VK_FALSE)
                               .SetFixedViewport(kDirectionalMapSize, kDirectionalMapSize)
                               .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4))
                               .SetVertexLayout(kCasterVertexLayout, LOAD_VERTEX_POSITIONS)
                               .SetDynamicStatesEnabled(false)
                               .Build();

    _PointPipeline = PipelineBuilder(_Context)
                         .SetRenderPass(_PointRenderPass->GetHandle())
                         .SetDescriptorSetLayout(_SetLayout)
                         .SetVertexShader("assets/shaders/pointShadowPassVERT.spv")
                         .SetFragmentShader("assets/shaders/pointShadowPassFRAG.spv")
                         .SetGeometryShader("assets/shaders/pointShadowPassGEOM.spv")
                         .SetBlending(VK_FALSE)
                         .SetFixedViewport(kPointMapSize, kPointMapSize)
                         .SetDepthBias(1.25f, 0.0f, 1.75f)
                         .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, offsetof(PointShadowPushConstants, Model), sizeof(glm::mat4))
                         .AddPushConstant(VK_SHADER_STAGE_GEOMETRY_BIT, offsetof(PointShadowPushConstants, LightIndex), sizeof(glm::vec4))
                         .AddPushConstant(VK_SHADER_STAGE_FRAGMENT_BIT, offsetof(PointShadowPushConstants, LightPosition), sizeof(glm::vec4) * 2)
                         .SetVertexLayout(kCasterVertexLayout, LOAD_VERTEX_POSITIONS)
                         .SetDynamicStatesEnabled(false)
                         .Build();
}

void ShadowPass::CheckScene(Scene& InScene) const
{
    for (const Ref<StaticMeshObject>& caster : InScene.GetShadowCasters())
    {
        ENSURE(
            caster->GetModel()->GetVertexLayout() == kCasterVertexLayout,
            "Shadow caster '" + caster->GetName() + "' has a model whose vertex layout the shadow pipelines can't read (they expect every attribute).");
    }
}

void ShadowPass::WriteUniforms(Scene& InScene, GlobalUniforms& OutUniforms) const
{
    const glm::vec3 sunPosition     = InScene.GetDirectionalLight()->GetPosition();
    OutUniforms.directionalLightMVP = _DirectionalProjection * glm::lookAt(sunPosition, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    OutUniforms.enablePointLightShadows = glm::vec4(_PointLightShadows ? 1.0f : 0.0f);
    OutUniforms.pointFarPlane           = glm::vec4(kPointFarPlane);

    // One view per cube face, in the cubemap's layer order: +X, -X, +Y, -Y, +Z, -Z. The up vectors are the cubemap
    // convention's (its faces are seen from inside the cube).
    const std::vector<Ref<LightObject>>& lights     = InScene.GetPointLights();
    const uint32_t                       lightCount = std::min<uint32_t>(static_cast<uint32_t>(lights.size()), kMaxShadowedPointLights);
    for (uint32_t i = 0; i < lightCount; i++)
    {
        const glm::vec3 p                = lights[i]->GetPosition();
        OutUniforms.shadowMatrices[i][0] = _PointProjection * glm::lookAt(p, p + glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f));
        OutUniforms.shadowMatrices[i][1] = _PointProjection * glm::lookAt(p, p + glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f));
        OutUniforms.shadowMatrices[i][2] = _PointProjection * glm::lookAt(p, p + glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        OutUniforms.shadowMatrices[i][3] = _PointProjection * glm::lookAt(p, p + glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
        OutUniforms.shadowMatrices[i][4] = _PointProjection * glm::lookAt(p, p + glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, -1.0f, 0.0f));
        OutUniforms.shadowMatrices[i][5] = _PointProjection * glm::lookAt(p, p + glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, -1.0f, 0.0f));
    }
}

ShadowPass::Outputs ShadowPass::AddToGraph(RenderGraph& InGraph, Scene& InScene, uint32_t InUniformOffset)
{
    // The record functions run later, in RenderGraph::Execute, so everything they use is captured by value.
    const std::vector<Ref<StaticMeshObject>> casters = InScene.GetShadowCasters();

    Outputs outputs;
    outputs.DirectionalMap =
        InGraph.CreateTexture("DirectionalShadowMap", _DirectionalMap->GetVKImage(), VK_FORMAT_D32_SFLOAT, kDirectionalMapSize, kDirectionalMapSize, false);

    InGraph.AddPass(
        "DirectionalShadow",
        [&](RGPass& pass)
        {
            pass.Writes     = { outputs.DirectionalMap };
            pass.RecordFunc = [this, casters, InUniformOffset](VkCommandBuffer cmd)
            {
                _DirectionalRenderPass->Begin(cmd, *_DirectionalFramebuffer, "Directional Shadow Pass");
                CommandBuffer::BindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _DirectionalPipeline);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _DirectionalPipeline->GetPipelineLayout(), 0, 1, &_Set, 1, &InUniformOffset);

                for (const Ref<StaticMeshObject>& caster : casters)
                {
                    const glm::mat4 transform = caster->GetTransform();
                    CommandBuffer::PushConstants(cmd, _DirectionalPipeline->GetPipelineLayout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &transform);
                    caster->GetModel()->DrawGeometry(cmd);
                }

                _DirectionalRenderPass->End(cmd);
            };
        });

    if (NOT _PointLightShadows)
    {
        return outputs;
    }

    for (uint32_t i = 0; i < kMaxShadowedPointLights; i++)
    {
        outputs.PointMaps.push_back(
            InGraph.CreateTexture("PointShadow_" + std::to_string(i), _PointMaps[i]->GetVKImage(), VK_FORMAT_D32_SFLOAT, kPointMapSize, kPointMapSize, false));
    }

    std::vector<glm::vec3> lightPositions;
    for (const Ref<LightObject>& light : InScene.GetPointLights())
    {
        if (lightPositions.size() == kMaxShadowedPointLights)
        {
            break;
        }
        lightPositions.push_back(light->GetPosition());
    }

    InGraph.AddPass(
        "PointShadow",
        [&](RGPass& pass)
        {
            pass.Writes     = outputs.PointMaps;
            pass.RecordFunc = [this, casters, lightPositions, InUniformOffset](VkCommandBuffer cmd)
            {
                const VkPipelineLayout layout = _PointPipeline->GetPipelineLayout();

                // Every cubemap goes through its render pass, also those of lights the scene doesn't have: the pass
                // clears them to "nothing in the way" and leaves them in the layout the PBR set says they're in.
                for (uint32_t i = 0; i < kMaxShadowedPointLights; i++)
                {
                    _PointRenderPass->Begin(cmd, *_PointFramebuffers[i], ("Point Shadow Pass " + std::to_string(i)).c_str());

                    if (i < lightPositions.size())
                    {
                        CommandBuffer::BindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _PointPipeline);
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &_Set, 1, &InUniformOffset);

                        PointShadowPushConstants pc;
                        pc.LightIndex    = glm::vec4(static_cast<float>(i));
                        pc.LightPosition = glm::vec4(lightPositions[i], 1.0f);
                        pc.FarPlane      = glm::vec4(kPointFarPlane);
                        CommandBuffer::PushConstants(
                            cmd, layout, VK_SHADER_STAGE_GEOMETRY_BIT, offsetof(PointShadowPushConstants, LightIndex), sizeof(glm::vec4), &pc.LightIndex);
                        CommandBuffer::PushConstants(
                            cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, offsetof(PointShadowPushConstants, LightPosition), sizeof(glm::vec4) * 2, &pc.LightPosition);

                        for (const Ref<StaticMeshObject>& caster : casters)
                        {
                            pc.Model = caster->GetTransform();
                            CommandBuffer::PushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, offsetof(PointShadowPushConstants, Model), sizeof(glm::mat4), &pc.Model);
                            caster->GetModel()->DrawGeometry(cmd);
                        }
                    }

                    _PointRenderPass->End(cmd);
                }
            };
        });

    return outputs;
}

void ShadowPass::DrawImGui()
{
    ImGui::Checkbox("Point light shadows", &_PointLightShadows);
}

const Ref<Image>& ShadowPass::GetDirectionalMap() const
{
    return _DirectionalMap;
}

const std::vector<Ref<Image>>& ShadowPass::GetPointMaps() const
{
    return _PointMaps;
}
