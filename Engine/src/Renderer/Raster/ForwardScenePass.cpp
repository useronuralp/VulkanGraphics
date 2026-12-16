#include "ForwardScenePass.h"

#include "CommandBuffer.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "FrameUniforms.h"
#include "Framebuffer.h"
#include "Image.h"
#include "Material.h"
#include "Mesh.h"
#include "Model.h"
#include "ParticleSystem.h"
#include "PhysicalDevice.h"
#include "Pipeline.h"
#include "Renderer/RenderPass.h"
#include "Scene.h"
#include "StaticMeshObject.h"
#include "Surface.h"
#include "Utils.h"
#include "VulkanContext.h"

namespace
{
// emissiveShader.vert's push constants: the debug cubes and emissive objects.
struct UnlitPushConstants
{
    glm::mat4 Model;
    glm::vec4 Color;
};
} // namespace

ForwardScenePass::ForwardScenePass(VulkanContext& InContext, const Ref<DescriptorPool>& InPool, const FrameUniformBuffer& InUniforms, const ShadowPass& InShadows)
    : _Context(InContext), _Pool(InPool), _UniformBuffer(InUniforms.GetVKBuffer())
{
    CreateRenderPass();
    CreateTargets();
    CreateSamplers();
    CreateDescriptorSets(InUniforms, InShadows);
    CreatePipelines();

    _PBRMaterial      = make_s<Material>("PBR", _PBRPipeline);
    _EmissiveMaterial = make_s<Material>("Emissive", _EmissivePipeline);
    _SkyboxMaterial   = make_s<Material>("Skybox", _SkyboxPipeline);
    _CubeMaterial     = make_s<Material>("Cube", _CubePipeline);
}

ForwardScenePass::~ForwardScenePass()
{
    VkDevice device = _Context.GetDevice()->GetVKDevice();
    vkDestroySampler(device, _MaterialSampler, nullptr);
    vkDestroySampler(device, _ShadowMapSampler, nullptr);
    vkDestroySampler(device, _CubemapSampler, nullptr);
}

void ForwardScenePass::CreateRenderPass()
{
    RenderPass::AttachmentInfo colorAttachment{
        VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, { 0.0f, 0.0f, 0.0f, 1.0f }
    };
    RenderPass::AttachmentInfo depthAttachment{
        Utils::FindDepthFormat(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, { 1.0f, 0.0f }
    };

    VkSubpassDependency dep{};
    dep.srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass    = 0;
    dep.srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dep.dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    _RenderPass = make_u<RenderPass>(_Context, RenderPass::CreateInfo{ { colorAttachment, depthAttachment }, { dep }, true, "HDR Render Pass" });
}

void ForwardScenePass::CreateTargets()
{
    const VkExtent2D extent = _Context.GetSurface()->GetVKExtent();

    _ColorImage = make_s<Image>(extent.width, extent.height, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ImageType::COLOR);
    // Sampled as well: the depth of field pass reads it.
    _DepthImage = make_s<Image>(extent.width, extent.height, Utils::FindDepthFormat(), VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ImageType::DEPTH);

    _Framebuffer = make_s<Framebuffer>(_RenderPass->GetHandle(), std::vector<VkImageView>{ _ColorImage->GetImageView(), _DepthImage->GetImageView() }, extent.width, extent.height);
}

void ForwardScenePass::OnResize()
{
    CreateTargets();
}

void ForwardScenePass::CreateSamplers()
{
    // One sampler for every material texture: nearest filtering, tiling, anisotropic. The mip range is left open
    // because it serves textures with any number of mips.
    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter        = VK_FILTER_NEAREST;
    samplerInfo.minFilter        = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode       = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU     = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV     = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW     = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.anisotropyEnable = VK_TRUE;
    samplerInfo.maxAnisotropy    = _Context.GetPhysicalDevice()->GetVKProperties().limits.maxSamplerAnisotropy;
    samplerInfo.borderColor      = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.compareOp        = VK_COMPARE_OP_ALWAYS;
    samplerInfo.minLod           = 0.0f;
    samplerInfo.maxLod           = VK_LOD_CLAMP_NONE;
    ENSURE(vkCreateSampler(_Context.GetDevice()->GetVKDevice(), &samplerInfo, nullptr, &_MaterialSampler) == VK_SUCCESS, "Failed to create the PBR texture sampler.");

    _ShadowMapSampler = Utils::CreateSampler(ImageType::DEPTH, VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_FALSE);
    _CubemapSampler   = Utils::CreateCubemapSampler();
}

void ForwardScenePass::CreateDescriptorSets(const FrameUniformBuffer& InUniforms, const ShadowPass& InShadows)
{
    constexpr VkDescriptorType kUniforms = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    const VkBuffer             buffer    = InUniforms.GetVKBuffer();

    // PBR. Binding 1 is the bindless material texture array, sized for the worst case. PARTIALLY_BOUND: only the
    // elements the scene uses get written (SetScene), which is fine as long as the shaders only read those.
    _PBRLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, kUniforms, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxMaterialTextures, VK_SHADER_STAGE_FRAGMENT_BIT, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT },
        { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
        { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxShadowedPointLights, VK_SHADER_STAGE_FRAGMENT_BIT },
    });
    _PBRPool = make_s<DescriptorPool>(
        1,
        std::vector<VkDescriptorPoolSize>{
            { kUniforms, 1 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxMaterialTextures + 1 + kMaxShadowedPointLights },
        });
    _PBRSet = _PBRPool->Allocate(*_PBRLayout);

    Utils::UpdateDescriptorSet(_PBRSet, buffer, 0, sizeof(GlobalUniforms), 0, kUniforms);
    Utils::UpdateDescriptorSet(_PBRSet, _ShadowMapSampler, InShadows.GetDirectionalMap()->GetImageView(), 2, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    for (uint32_t i = 0; i < kMaxShadowedPointLights; i++)
    {
        Utils::UpdateDescriptorSet(_PBRSet, _CubemapSampler, InShadows.GetPointMaps()[i]->GetImageView(), 3, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, i);
    }

    // Skybox. The cubemap (binding 1) is the scene's: SetScene writes it.
    _SkyboxLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, kUniforms, 1, VK_SHADER_STAGE_VERTEX_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    });
    _SkyboxSet = _Pool->Allocate(*_SkyboxLayout);
    Utils::UpdateDescriptorSet(_SkyboxSet, buffer, 0, kViewProjectionUniformsSize, 0, kUniforms);

    _UnlitLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, kUniforms, 1, VK_SHADER_STAGE_VERTEX_BIT },
    });
    _UnlitSet = _Pool->Allocate(*_UnlitLayout);
    Utils::UpdateDescriptorSet(_UnlitSet, buffer, 0, kViewProjectionUniformsSize, 0, kUniforms);

    _ParticleLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, kUniforms, 1, VK_SHADER_STAGE_VERTEX_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    });
}

void ForwardScenePass::CreatePipelines()
{
    const VkRenderPass renderPass = _RenderPass->GetHandle();

    // Lit objects: models with every vertex attribute.
    _PBRPipeline = PipelineBuilder(_Context)
                       .SetRenderPass(renderPass)
                       .SetDescriptorSetLayout(_PBRLayout)
                       .SetVertexShader("assets/shaders/PBRShaderVERT.spv")
                       .SetFragmentShader("assets/shaders/PBRShaderFRAG.spv")
                       .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4))
                       // The mesh's material texture indices for the fragment shader, right after the vertex shader's model matrix.
                       .AddPushConstant(VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(glm::mat4), sizeof(MaterialTextureTable::MeshTextures))
                       .SetVertexLayout(VertexLayout::FromFlags(LOAD_ALL), LOAD_ALL)
                       .Build();

    // The rest only need positions, and their models store nothing else.
    const VertexLayout positionsOnly = VertexLayout::FromFlags(LOAD_VERTEX_POSITIONS);

    _SkyboxPipeline = PipelineBuilder(_Context)
                          .SetRenderPass(renderPass)
                          .SetDescriptorSetLayout(_SkyboxLayout)
                          .SetVertexShader("assets/shaders/cubemapVERT.spv")
                          .SetFragmentShader("assets/shaders/cubemapFRAG.spv")
                          .SetDepthTest(VK_FALSE)
                          .SetDepthWrite(VK_FALSE)
                          .SetBlending(VK_FALSE)
                          .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4))
                          .SetVertexLayout(positionsOnly, LOAD_VERTEX_POSITIONS)
                          .Build();

    // Debug cubes and emissive objects share the shaders; only the cubes are drawn without blending.
    _CubePipeline = PipelineBuilder(_Context)
                        .SetRenderPass(renderPass)
                        .SetDescriptorSetLayout(_UnlitLayout)
                        .SetVertexShader("assets/shaders/emissiveShaderVERT.spv")
                        .SetFragmentShader("assets/shaders/emissiveShaderFRAG.spv")
                        .SetBlending(VK_FALSE)
                        .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(UnlitPushConstants))
                        .SetVertexLayout(positionsOnly, LOAD_VERTEX_POSITIONS)
                        .Build();

    _EmissivePipeline = PipelineBuilder(_Context)
                            .SetRenderPass(renderPass)
                            .SetDescriptorSetLayout(_UnlitLayout)
                            .SetVertexShader("assets/shaders/emissiveShaderVERT.spv")
                            .SetFragmentShader("assets/shaders/emissiveShaderFRAG.spv")
                            .AddPushConstant(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(UnlitPushConstants))
                            .SetVertexLayout(positionsOnly, LOAD_VERTEX_POSITIONS)
                            .Build();

    // Particles are points with their own vertex format (Particle), not models.
    _ParticlePipeline = PipelineBuilder(_Context)
                            .SetRenderPass(renderPass)
                            .SetDescriptorSetLayout(_ParticleLayout)
                            .SetVertexShader("assets/shaders/particleVERT.spv")
                            .SetFragmentShader("assets/shaders/particleFRAG.spv")
                            .SetDepthWrite(VK_FALSE)
                            .SetTopology(VK_PRIMITIVE_TOPOLOGY_POINT_LIST)
                            .SetAlphaBlendFactors(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ZERO)
                            .AddPushConstant(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4))
                            .SetVertexBindings({ { 0, sizeof(Particle), VK_VERTEX_INPUT_RATE_VERTEX } })
                            .SetVertexAttributes({
                                { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Particle, Position) },
                                { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Particle, Color) },
                                { 2, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, Alpha) },
                                { 3, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, SizeRadius) },
                                { 4, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, Rotation) },
                                { 5, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, RowOffset) },
                                { 6, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, ColumnOffset) },
                                { 7, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, RowCellSize) },
                                { 8, 0, VK_FORMAT_R32_SFLOAT, offsetof(Particle, ColumnCellSize) },
                            })
                            .Build();
}

void ForwardScenePass::SetScene(Scene& InScene)
{
    // Every object is drawn with the pipeline of the list it's in, so its material has to be that pipeline's, and its
    // model has to have the vertex layout that pipeline reads.
    auto check = [](const StaticMeshObject& InObject, const Ref<Material>& InExpected)
    {
        ENSURE(
            InObject.GetMaterial() == InExpected,
            "'" + InObject.GetName() + "' is in the scene list drawn with the " + InExpected->GetName() + " material, but has a different material.");
        ENSURE(
            InObject.GetModel()->GetVertexLayout() == *InExpected->GetVertexLayout(),
            "'" + InObject.GetName() + "' has a model whose vertex layout the " + InExpected->GetName() + " pipeline can't read. Load it with other LoadingFlags.");
    };
    for (const Ref<StaticMeshObject>& object : InScene.GetMeshObjects())
    {
        check(*object, _PBRMaterial);
    }
    for (const Ref<StaticMeshObject>& object : InScene.GetEmissiveObjects())
    {
        check(*object, _EmissiveMaterial);
    }
    for (const Ref<StaticMeshObject>& object : InScene.GetDebugObjects())
    {
        check(*object, _CubeMaterial);
    }
    if (InScene.GetSkybox())
    {
        check(*InScene.GetSkybox(), _SkyboxMaterial);
    }

    // Objects that share a Model share its meshes; the table adds each mesh once.
    _MaterialTextures.Clear();
    for (const Ref<StaticMeshObject>& object : InScene.GetMeshObjects())
    {
        for (const Mesh* mesh : object->GetModel()->GetMeshes())
        {
            _MaterialTextures.Add(*mesh);
        }
    }
    _MaterialTextures.WriteDescriptors(_PBRSet, 1, _MaterialSampler);

    if (InScene.GetSkybox())
    {
        const Ref<Image> cubemap = InScene.GetSkybox()->GetModel()->GetMeshes()[0]->GetCubemapTexture();
        Utils::UpdateDescriptorSet(_SkyboxSet, _CubemapSampler, cubemap->GetImageView(), 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

ForwardScenePass::Outputs ForwardScenePass::AddToGraph(
    RenderGraph& InGraph, Scene& InScene, uint32_t InUniformOffset, const glm::mat4& InView, const ShadowPass::Outputs& InShadows)
{
    const uint32_t width  = _ColorImage->GetWidth();
    const uint32_t height = _ColorImage->GetHeight();

    Outputs outputs;
    outputs.Color = InGraph.CreateTexture("SceneColorHDR", _ColorImage->GetVKImage(), VK_FORMAT_R16G16B16A16_SFLOAT, width, height, true);
    outputs.Depth = InGraph.CreateTexture("SceneDepth", _DepthImage->GetVKImage(), Utils::FindDepthFormat(), width, height, false);

    InGraph.AddPass(
        "HDR Scene",
        [&](RGPass& pass)
        {
            pass.Reads = { InShadows.DirectionalMap };
            pass.Reads.insert(pass.Reads.end(), InShadows.PointMaps.begin(), InShadows.PointMaps.end());
            pass.Writes = { outputs.Color, outputs.Depth };
            // Runs later, in RenderGraph::Execute: capture by value. The scene outlives the frame.
            pass.RecordFunc = [this, scene = &InScene, InUniformOffset, view = InView](VkCommandBuffer cmd) { Record(cmd, *scene, InUniformOffset, view); };
        });

    return outputs;
}

void ForwardScenePass::Record(VkCommandBuffer InCmd, Scene& InScene, uint32_t InUniformOffset, const glm::mat4& InView)
{
    _RenderPass->Begin(InCmd, *_Framebuffer, "HDR Pass");
    // Every pipeline here has a dynamic viewport and scissor, so setting them once covers all of them.
    CommandBuffer::SetViewportAndScissor(InCmd, { _ColorImage->GetWidth(), _ColorImage->GetHeight() });

    if (InScene.GetSkybox())
    {
        DrawSkybox(InCmd, *InScene.GetSkybox(), InUniformOffset, InView);
    }
    DrawUnlit(InCmd, InScene.GetDebugObjects(), *_CubeMaterial, InUniformOffset);
    DrawPBR(InCmd, InScene.GetMeshObjects(), InUniformOffset);
    DrawUnlit(InCmd, InScene.GetEmissiveObjects(), *_EmissiveMaterial, InUniformOffset);
    DrawParticles(InCmd, InScene, InUniformOffset);

    _RenderPass->End(InCmd);
}

void ForwardScenePass::DrawSkybox(VkCommandBuffer InCmd, StaticMeshObject& InSkybox, uint32_t InUniformOffset, const glm::mat4& InView)
{
    const VkPipelineLayout layout = _SkyboxPipeline->GetPipelineLayout();
    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _SkyboxPipeline);
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &_SkyboxSet, 1, &InUniformOffset);

    // The view without its translation: the sky is infinitely far away, so moving the camera doesn't move it.
    const glm::mat4 rotationOnly = glm::mat4(glm::mat3(InView));
    CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &rotationOnly);
    InSkybox.GetModel()->Draw(InCmd);
}

void ForwardScenePass::DrawUnlit(VkCommandBuffer InCmd, const std::vector<Ref<StaticMeshObject>>& InObjects, const Material& InMaterial, uint32_t InUniformOffset)
{
    if (InObjects.empty())
    {
        return;
    }

    const VkPipelineLayout layout = InMaterial.GetPipelineLayout();
    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, InMaterial.GetPipeline());
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &_UnlitSet, 1, &InUniformOffset);

    for (const Ref<StaticMeshObject>& object : InObjects)
    {
        const UnlitPushConstants pc{ object->GetTransform(), glm::vec4(object->GetEmission(), 1.0f) };
        CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);

        // Debug cubes are plain vertex arrays (no index buffer); emissive objects are loaded models.
        const Ref<Model> model = object->GetModel();
        if (model->GetIBO())
        {
            model->DrawGeometry(InCmd);
        }
        else
        {
            model->Draw(InCmd);
        }
    }
}

void ForwardScenePass::DrawPBR(VkCommandBuffer InCmd, const std::vector<Ref<StaticMeshObject>>& InObjects, uint32_t InUniformOffset)
{
    // One set for every PBR object (the material textures are one bindless array): each mesh pushes the indices of its
    // own three textures instead.
    const VkPipelineLayout layout = _PBRPipeline->GetPipelineLayout();
    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _PBRPipeline);
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &_PBRSet, 1, &InUniformOffset);

    for (const Ref<StaticMeshObject>& object : InObjects)
    {
        const glm::mat4 transform = object->GetTransform();
        CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &transform);
        object->GetModel()->DrawGeometry(
            InCmd,
            [&](const Mesh& InMesh)
            {
                const MaterialTextureTable::MeshTextures* textures = _MaterialTextures.Find(InMesh);
                ENSURE(textures != nullptr, "A PBR mesh has no material textures. Was its object added to the scene after SetScene?");
                CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(glm::mat4), sizeof(*textures), textures);
            });
    }
}

void ForwardScenePass::DrawParticles(VkCommandBuffer InCmd, Scene& InScene, uint32_t InUniformOffset)
{
    const VkPipelineLayout layout = _ParticlePipeline->GetPipelineLayout();
    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _ParticlePipeline);

    // Brightness multipliers (particle.frag, x only).
    const glm::vec4 sparkBrightness(5.0f, 0.0f, 0.0f, 0.0f);
    const glm::vec4 flameBrightness(4.0f, 0.0f, 0.0f, 0.0f);
    const glm::vec4 dustBrightness(1.0f, 0.0f, 0.0f, 0.0f);

    CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4), &sparkBrightness);
    for (const Ref<TorchFireGroup>& group : InScene.GetTorchGroups())
    {
        group->Sparks->Draw(InCmd, layout, InUniformOffset);
    }

    CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4), &flameBrightness);
    for (const Ref<TorchFireGroup>& group : InScene.GetTorchGroups())
    {
        group->Flame->Draw(InCmd, layout, InUniformOffset);
    }

    if (InScene.GetAmbientParticles())
    {
        CommandBuffer::PushConstants(InCmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4), &dustBrightness);
        InScene.GetAmbientParticles()->Draw(InCmd, layout, InUniformOffset);
    }
}

Ref<ParticleSystem> ForwardScenePass::CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture)
{
    Ref<ParticleSystem> particles = make_s<ParticleSystem>(InSpecs, InTexture, _ParticleLayout, _Pool);
    particles->SetUBO(_UniformBuffer, kParticleUniformsSize);
    return particles;
}

Ref<Material> ForwardScenePass::GetPBRMaterial() const
{
    return _PBRMaterial;
}

Ref<Material> ForwardScenePass::GetEmissiveMaterial() const
{
    return _EmissiveMaterial;
}

Ref<Material> ForwardScenePass::GetSkyboxMaterial() const
{
    return _SkyboxMaterial;
}

Ref<Material> ForwardScenePass::GetCubeMaterial() const
{
    return _CubeMaterial;
}

const Ref<Image>& ForwardScenePass::GetColorImage() const
{
    return _ColorImage;
}

const Ref<Image>& ForwardScenePass::GetDepthImage() const
{
    return _DepthImage;
}
