#include "PathTracer.h"

#include "AccelerationStructure.h"
#include "Buffer.h"
#include "Camera.h"
#include "CommandBuffer.h"
#include "ComputePipeline.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "DeviceRequirements.h"
#include "EmissiveLights.h"
#include "EngineInternal.h"
#include "Framebuffer.h"
#include "Image.h"
#include "LightObject.h"
#include "Mesh.h"
#include "Model.h"
#include "PathTracerBloom.h"
#include "PhysicalDevice.h"
#include "Pipeline.h"
#include "RayTracingPipeline.h"
#include "Renderer/RenderPass.h"
#include "Scene.h"
#include "StaticMeshObject.h"
#include "Surface.h"
#include "Swapchain.h"
#include "VulkanContext.h"

#include <algorithm>
#include <cmath>
#include <imgui_impl_vulkan.h>
#include <unordered_map>

extern FrameSync GFrameSync;

namespace
{
// The trace pass is either the Cornell compute pass or the scene's ray-tracing pass, depending on the View in
// ImGui, and the view can change between frames, so barriers name both stages: "whichever trace pass ran". The
// one that didn't run simply has nothing to wait for.
constexpr VkPipelineStageFlags kTraceStages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;

// A barrier answers two questions:
//   execution: which earlier stages must finish before which later stages may start (src/dstStage)
//   memory:    which earlier writes must be made visible to which later accesses   (src/dstAccess)
// A global (VkMemoryBarrier) one covers every image and buffer at once. All our images stay in GENERAL layout
// after their first use, so no layout changes are needed, and one barrier between passes covers the output,
// emission and bloom images together.
void GlobalBarrier(VkCommandBuffer InCmd, VkPipelineStageFlags InSrcStage, VkAccessFlags InSrcAccess, VkPipelineStageFlags InDstStage, VkAccessFlags InDstAccess)
{
    VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    barrier.srcAccessMask = InSrcAccess;
    barrier.dstAccessMask = InDstAccess;
    vkCmdPipelineBarrier(InCmd, InSrcStage, InDstStage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

// A fresh image starts in UNDEFINED; this moves it to GENERAL (the only layout storage images can be used in,
// and one sampling is allowed from too) and keeps it there for good.
void InitialiseToGeneral(VkCommandBuffer InCmd, VkImage InImage)
{
    VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.oldLayout                   = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout                   = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcAccessMask               = 0;
    barrier.dstAccessMask               = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    barrier.srcQueueFamilyIndex         = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex         = VK_QUEUE_FAMILY_IGNORED;
    barrier.image                       = InImage;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(InCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kTraceStages, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

bool IsSRGBFormat(VkFormat InFormat)
{
    switch (InFormat)
    {
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
            return true;
        default:
            return false;
    }
}

VkDescriptorSet AllocateDescriptorSet(VkDevice InDevice, const DescriptorPool& InPool, DescriptorSetLayout& InLayout)
{
    VkDescriptorSetAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    allocInfo.descriptorPool     = InPool.GetDescriptorPool();
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts        = &InLayout.GetDescriptorLayout();

    VkDescriptorSet set = VK_NULL_HANDLE;
    ENSURE(vkAllocateDescriptorSets(InDevice, &allocInfo, &set) == VK_SUCCESS, "Failed to allocate a path tracer descriptor set.");
    return set;
}

VkWriteDescriptorSet ImageWrite(VkDescriptorSet InSet, uint32_t InBinding, VkDescriptorType InType, const VkDescriptorImageInfo* InInfo)
{
    VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet          = InSet;
    write.dstBinding      = InBinding;
    write.descriptorCount = 1;
    write.descriptorType  = InType;
    write.pImageInfo      = InInfo;
    return write;
}

// glm stores a matrix column by column (m[column][row]). A TLAS instance wants VkTransformMatrixKHR: 3 rows x 4
// columns stored row by row, without the bottom row (always 0 0 0 1 for an affine transform). So: transpose
// and keep 3 rows. Copying the glm matrix's memory straight in would compile and silently give sheared garbage.
VkTransformMatrixKHR ToVkTransform(const glm::mat4& InMatrix)
{
    VkTransformMatrixKHR transform{};
    for (int row = 0; row < 3; row++)
    {
        for (int column = 0; column < 4; column++)
        {
            transform.matrix[row][column] = InMatrix[column][row];
        }
    }
    return transform;
}
} // namespace

VulkanPathTracer::VulkanPathTracer(VulkanContext& InContext, Ref<Swapchain> InSwapchain, Ref<Camera> InCamera)
    : VulkanRendererBase(InContext, InSwapchain, InCamera)
{
}

void VulkanPathTracer::Init()
{
    // The device enabled the RT extensions (ResolveDeviceRequirementsFor); entry points and limits are ours to fetch.
    _RTContext.Init(_Context.GetDevice()->GetVKDevice(), _Context.GetPhysicalDevice()->GetVKPhysicalDevice());
    UpdateViewport_Scissor();

    ENSURE(
        _Context.GetPhysicalDevice()->GetVKProperties().limits.maxPushConstantsSize >= sizeof(TracePushConstants),
        "The GPU's maxPushConstantsSize is smaller than the path tracer's push constants.");

    // Shared swapchain infrastructure from the base. InitImGui() (called right after Init) needs the render pass.
    CreateSwapchainRenderPass();
    CreateSwapchainFramebuffers();
    CreateCommandBuffers();

    // Private pool for exactly our 2 sets (output + scene): their descriptors, counted per type.
    _DescriptorPool = make_s<DescriptorPool>(
        2,
        std::vector<VkDescriptorPoolSize>{
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 }, // output image (in both sets) + emission image
            { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 },                              // geometry table
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxSceneTextures + 1 }, // material textures + bloom result
        });

    CreateOutputImages();
    CreateTextureSampler();
    CreateDescriptorSets();
    UpdateOutputDescriptors();
    CreateTracePasses();
    CreateDisplayPipeline();

    // The surface prefers R8G8B8A8_UNORM, which does NOT encode sRGB on write. If we ever end up with
    // an *_SRGB swapchain format the hardware does it for us, and doing it again would wash the image out.
    _DisplayParams.EncodeSRGB = IsSRGBFormat(_Context.GetSurface()->GetVKSurfaceFormat().format) ? 0u : 1u;
}

void VulkanPathTracer::SetScene(const Ref<Scene>& InScene)
{
    VulkanRendererBase::SetScene(InScene);

    // The scene's directional light becomes the sun. Like the raster renderer, its position is a point the light
    // shines from towards the origin, so the direction *towards* the sun is the normalised position.
    if (const Ref<LightObject> sun = _Scene->GetDirectionalLight())
    {
        if (glm::dot(sun->GetPosition(), sun->GetPosition()) > 0.0f)
        {
            _SunDirection = glm::normalize(sun->GetPosition());
        }
        _SunColor     = sun->GetColor();
        _SunIntensity = sun->GetIntensity();
    }

    BuildAccelerationStructures();
    ResetAccumulation();
}

void VulkanPathTracer::BuildAccelerationStructures()
{
    // A previous scene's structures may still be in use by frames in flight, and the scene descriptor set
    // that points at them can't be rewritten while a submitted command buffer uses it.
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());
    _TLAS.reset();
    _Lights.reset();
    _BLASes.clear();
    _GeometryTable.reset();
    _SceneTextures.clear();
    _TracedObjects.clear();
    _ObjectFirstRecords.clear();
    _ObjectBLASAddresses.clear();

    // What gets traced: the scene's mesh objects, then its emissive objects. This order is the TLAS instance order,
    // so it's also what gl_InstanceID indexes in the shaders.
    for (const Ref<StaticMeshObject>& object : _Scene->GetMeshObjects())
    {
        _TracedObjects.push_back(TracedObject{ .Object = object, .IsEmissiveObject = false });
    }
    for (const Ref<StaticMeshObject>& object : _Scene->GetEmissiveObjects())
    {
        _TracedObjects.push_back(TracedObject{ .Object = object, .IsEmissiveObject = true });
    }

    // Bindless texture array: every distinct texture once, in first-use order. Models share their fallback
    // textures between meshes, and meshes share material textures, so dedupe by image.
    std::unordered_map<const Image*, uint32_t> textureIndices;
    auto textureIndex = [&](const Ref<Image>& InImage) -> uint32_t
    {
        ENSURE(InImage != nullptr, "Every mesh of a path traced model needs its material textures (the loader supplies fallbacks).");
        auto [entry, inserted] = textureIndices.try_emplace(InImage.get(), static_cast<uint32_t>(_SceneTextures.size()));
        if (inserted)
        {
            _SceneTextures.push_back(InImage);
        }
        return entry->second;
    };

    // One BLAS per unique Model: objects that share a Model become instances of the same BLAS.
    struct BuiltModel
    {
        const AccelerationStructure* BLAS;
        uint32_t                     FirstRecord; // index of the model's first GeometryRecord
    };
    std::unordered_map<const Model*, BuiltModel> builtModels;
    std::vector<GeometryRecord>                  records;

    for (const TracedObject& traced : _TracedObjects)
    {
        const Model* model = traced.Object->GetModel().get();

        auto built = builtModels.find(model);
        if (built == builtModels.end())
        {
            const uint32_t firstRecord = static_cast<uint32_t>(records.size());
            _BLASes.push_back(BuildBottomLevel(_RTContext, *model, traced.Object->GetName(), records));
            built = builtModels.emplace(model, BuiltModel{ _BLASes.back().get(), firstRecord }).first;

            // BuildBottomLevel filled in everything but the texture indices, one record per mesh in mesh order.
            const std::vector<Mesh*>& meshes = model->GetMeshes();
            for (size_t i = 0; i < meshes.size(); i++)
            {
                GeometryRecord& record          = records[firstRecord + i];
                record.BaseColorTexture         = textureIndex(meshes[i]->GetAlbedo());
                record.NormalTexture            = textureIndex(meshes[i]->GetNormals());
                record.MetallicRoughnessTexture = textureIndex(meshes[i]->GetRoughnessMetallic());
            }
        }

        _ObjectFirstRecords.push_back(built->second.FirstRecord);
        _ObjectBLASAddresses.push_back(built->second.BLAS->GetDeviceAddress());
    }

    ENSURE(records.size() < (1u << 24), "Too many meshes: instanceCustomIndex only has 24 bits.");
    ENSURE(_SceneTextures.size() <= kMaxSceneTextures, "More distinct material textures than the bindless array holds (kMaxSceneTextures).");
    PrintInfo(
        "Path tracer scene: " + std::to_string(_TracedObjects.size()) + " objects, " + std::to_string(records.size()) + " meshes, " +
        std::to_string(_SceneTextures.size()) + " material textures");

    // Read by the hit shaders on every hit and by raygen for emitter sampling, so it lives in device-local memory.
    _GeometryTable = make_u<Buffer>(records.size() * sizeof(GeometryRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, records.data());
    _GeometryCount = static_cast<uint32_t>(records.size());

    // Which objects are lights, and how their triangles should be weighted (see EmissiveLights::LightKind).
    // Emissive objects get a light table even while their strength is 0, so ImGui can turn them on later.
    std::vector<Ref<StaticMeshObject>>    objects;
    std::vector<EmissiveLights::LightKind> kinds;
    for (size_t i = 0; i < _TracedObjects.size(); i++)
    {
        const TracedObject& traced = _TracedObjects[i];
        objects.push_back(traced.Object);

        bool hasEmissiveMaterial = false;
        for (size_t mesh = 0; mesh < traced.Object->GetModel()->GetMeshes().size(); mesh++)
        {
            hasEmissiveMaterial |= glm::dot(glm::vec3(records[_ObjectFirstRecords[i] + mesh].EmissiveFactor), glm::vec3(1.0f)) > 0.0f;
        }

        if (traced.IsEmissiveObject || traced.Object->GetEmissionStrength() > 0.0f)
        {
            kinds.push_back(EmissiveLights::LightKind::Override);
        }
        else
        {
            kinds.push_back(hasEmissiveMaterial ? EmissiveLights::LightKind::Material : EmissiveLights::LightKind::None);
        }
    }
    _Lights = make_u<EmissiveLights>(objects, _ObjectFirstRecords, kinds, records, MAX_FRAMES_IN_FLIGHT);

    // Created empty; the first frame builds it (objects start "moved", see UpdateObjects).
    _TLAS      = make_u<TopLevelAccelerationStructure>(_RTContext, static_cast<uint32_t>(_TracedObjects.size()), MAX_FRAMES_IN_FLIGHT);
    _TLASDirty = true;

    UpdateSceneDescriptors();
}

std::vector<VkAccelerationStructureInstanceKHR> VulkanPathTracer::MakeInstances()
{
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    instances.reserve(_TracedObjects.size());
    for (size_t i = 0; i < _TracedObjects.size(); i++)
    {
        VkAccelerationStructureInstanceKHR instance{};
        instance.transform = ToVkTransform(_TracedObjects[i].Object->GetTransform()); // the Sponza scale, the helmet's placement, ...
        // Free 24-bit value the hit shader reads as gl_InstanceCustomIndexEXT. We store where this model's
        // geometry records start, so record = gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT.
        instance.instanceCustomIndex = _ObjectFirstRecords[i];
        // ANDed with the cull mask each traceRayEXT passes; the instance is only hit if the result is non-zero.
        // 0xFF = every ray sees it. (Later: e.g. a bit for "casts shadows".)
        instance.mask = 0xFF;
        // Added when picking the hit record in the SBT. One hit shader for everything, so 0.
        instance.instanceShaderBindingTableRecordOffset = 0;
        // Hit both sides of every triangle: Sponza has single-sided cloth and walls, and we'll trace from inside.
        instance.flags                          = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        instance.accelerationStructureReference = _ObjectBLASAddresses[i];
        instances.push_back(instance);
    }
    return instances;
}

bool VulkanPathTracer::UpdateObjects(float InDeltaTime)
{
    // Moves and emission edits come from ImGui (or anything else holding the objects). Rather than have every
    // setter notify the renderer, compare against last frame: a few matrices per frame is nothing.
    bool changed = false;
    for (TracedObject& traced : _TracedObjects)
    {
        if (traced.SpinDegreesPerSecond != 0.0f)
        {
            traced.Object->Rotate(traced.SpinDegreesPerSecond * InDeltaTime, glm::vec3(0.0f, 1.0f, 0.0f));
        }

        const glm::mat4& transform = traced.Object->GetTransform();
        if (transform != traced.LastTransform)
        {
            traced.LastTransform = transform;
            _TLASDirty           = true; // instance transforms live in the TLAS
            changed              = true;
        }

        const glm::vec3 emission = traced.Object->GetEmission();
        if (emission != traced.LastEmission)
        {
            traced.LastEmission = emission; // read from EmissiveLights' per-frame tables: no TLAS rebuild needed
            changed             = true;
        }
    }
    return changed;
}

void VulkanPathTracer::CreateOutputImages()
{
    _OutputExtent = _Context.GetSurface()->GetVKExtent();

    // STORAGE: written by the trace pass with imageStore, read by the display pass with imageLoad.
    _OutputImage = make_s<Image>(_OutputExtent.width, _OutputExtent.height, VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT, ImageType::COLOR);
    // STORAGE for raygen's writes, SAMPLED for the bloom's filtered reads.
    _EmissionImage = make_s<Image>(
        _OutputExtent.width, _OutputExtent.height, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, ImageType::COLOR);

    // The bloom chain is sized from the output, so it's rebuilt with it.
    _Bloom.reset();
    _Bloom = make_u<PathTracerBloom>(_Context, _EmissionImage, _OutputExtent);

    _OutputNeedsLayoutInit = true;
    ResetAccumulation();
}

void VulkanPathTracer::CreateTextureSampler()
{
    // One sampler for every material texture: bilinear, tiling (glTF UVs routinely go outside 0..1). The hit
    // shaders always read mip 0 with textureLod (ray tracing has no screen-space derivatives to pick a mip from),
    // but the mip range is left open so a LOD scheme can be added without touching this.
    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter    = VK_FILTER_LINEAR;
    samplerInfo.minFilter    = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.minLod       = 0.0f;
    samplerInfo.maxLod       = VK_LOD_CLAMP_NONE;
    ENSURE(vkCreateSampler(_Context.GetDevice()->GetVKDevice(), &samplerInfo, nullptr, &_TextureSampler) == VK_SUCCESS, "Failed to create the path tracer texture sampler.");
}

void VulkanPathTracer::CreateDescriptorSets()
{
    // The output image is touched 1:1 per pixel, so it's a storage image everywhere: imageStore to write, imageLoad
    // to read. No sampler needed (and RGBA32F linear filtering isn't guaranteed anyway). The bloom result is half
    // resolution and gets scaled up, so the display pass samples it with filtering.
    _OutputSetLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    });

    // Stage flags say which shaders may see each binding: raygen writes the images and traces against the TLAS;
    // the hit shaders (closest hit for materials, any hit for alpha testing) read the geometry table and textures,
    // and raygen reads the geometry table too, to find the triangles it samples on emitters.
    // The texture array is sized for the worst case and PARTIALLY_BOUND: only the scene's textures get written,
    // and the shaders only ever index those.
    constexpr VkShaderStageFlags hitStages = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR | VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
    _SceneSetLayout                        = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR },
        { 1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR },
        { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, hitStages | VK_SHADER_STAGE_RAYGEN_BIT_KHR },
        { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxSceneTextures, hitStages, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT },
        { 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR },
    });

    const VkDevice device = _Context.GetDevice()->GetVKDevice();
    _OutputSet            = AllocateDescriptorSet(device, *_DescriptorPool, *_OutputSetLayout);
    _SceneSet             = AllocateDescriptorSet(device, *_DescriptorPool, *_SceneSetLayout);
}

void VulkanPathTracer::CreateTracePasses()
{
    _CornellPass = make_u<ComputePipeline>(
        _Context,
        ComputePipelineDesc{
            .ShaderPath       = "assets/shaders/ptCornellCOMP.spv",
            .SetLayouts       = { _OutputSetLayout },
            .PushConstantSize = sizeof(TracePushConstants),
            .GroupSize        = { 8, 8 },
        });

    _ScenePass = make_u<RayTracingPipeline>(
        _Context,
        _RTContext,
        RayTracingPipelineDesc{
            .RaygenShaderPath = "assets/shaders/ptSceneRGEN.spv",
            // Order = traceRayEXT missIndex: MISS_SURFACE (0) and MISS_SHADOW (1) in ptSceneCommon.glsl.
            .MissShaderPaths      = { "assets/shaders/ptSceneRMISS.spv", "assets/shaders/ptShadowRMISS.spv" },
            .ClosestHitShaderPath = "assets/shaders/ptSceneRCHIT.spv",
            .AnyHitShaderPath     = "assets/shaders/ptSceneRAHIT.spv",
            .SetLayouts           = { _SceneSetLayout },
            .PushConstantSize     = sizeof(TracePushConstants),
            // Closest hit reads the light tables' addresses (emission override, MIS density) from them too.
            .PushConstantStages = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
        });
}

void VulkanPathTracer::CreateDisplayPipeline()
{
    _DisplayPipeline = PipelineBuilder(_Context)
                           .SetRenderPass(_SwapchainRenderPass->GetHandle())
                           .SetDescriptorSetLayout(_OutputSetLayout)
                           .SetVertexShader("assets/shaders/ptDisplayVERT.spv")
                           .SetFragmentShader("assets/shaders/ptDisplayFRAG.spv")
                           .SetBlending(VK_FALSE)
                           .AddPushConstant(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(DisplayPushConstants))
                           .Build();
}

void VulkanPathTracer::UpdateOutputDescriptors()
{
    // Everything here is recreated on resize. Storage images must be in GENERAL when accessed; the bloom result is
    // sampled from GENERAL too (allowed, and it never leaves that layout).
    const VkDescriptorImageInfo outputInfo{ VK_NULL_HANDLE, _OutputImage->GetImageView(), VK_IMAGE_LAYOUT_GENERAL };
    const VkDescriptorImageInfo emissionInfo{ VK_NULL_HANDLE, _EmissionImage->GetImageView(), VK_IMAGE_LAYOUT_GENERAL };
    const VkDescriptorImageInfo bloomInfo{ _Bloom->GetSampler(), _Bloom->GetResult()->GetImageView(), VK_IMAGE_LAYOUT_GENERAL };

    const VkWriteDescriptorSet writes[] = {
        ImageWrite(_OutputSet, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outputInfo),
        ImageWrite(_OutputSet, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bloomInfo),
        ImageWrite(_SceneSet, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outputInfo),
        ImageWrite(_SceneSet, 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &emissionInfo),
    };
    vkUpdateDescriptorSets(_Context.GetDevice()->GetVKDevice(), static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
}

void VulkanPathTracer::UpdateSceneDescriptors()
{
    // An acceleration structure is neither an image nor a buffer, so none of VkWriteDescriptorSet's pImageInfo /
    // pBufferInfo / pTexelBufferView fit. It goes in a struct chained on pNext instead. The handle stays the same
    // across in-frame rebuilds, so this is written once per scene.
    const VkAccelerationStructureKHR             tlas = _TLAS->GetHandle();
    VkWriteDescriptorSetAccelerationStructureKHR tlasInfo{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR };
    tlasInfo.accelerationStructureCount = 1;
    tlasInfo.pAccelerationStructures    = &tlas;

    VkDescriptorBufferInfo tableInfo{};
    tableInfo.buffer = _GeometryTable->GetVKBuffer();
    tableInfo.offset = 0;
    tableInfo.range  = VK_WHOLE_SIZE;

    VkWriteDescriptorSet writes[3]{};
    writes[0]                 = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    writes[0].pNext           = &tlasInfo;
    writes[0].dstSet          = _SceneSet;
    writes[0].dstBinding      = 1;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;

    writes[1]                 = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    writes[1].dstSet          = _SceneSet;
    writes[1].dstBinding      = 2;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].pBufferInfo     = &tableInfo;

    // Bindless textures: array elements 0..N-1 of binding 3, one per scene texture. The loader leaves material
    // textures in SHADER_READ_ONLY_OPTIMAL after uploading them.
    std::vector<VkDescriptorImageInfo> textureInfos;
    textureInfos.reserve(_SceneTextures.size());
    for (const Ref<Image>& texture : _SceneTextures)
    {
        textureInfos.push_back(VkDescriptorImageInfo{ _TextureSampler, texture->GetImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL });
    }

    writes[2]                 = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    writes[2].dstSet          = _SceneSet;
    writes[2].dstBinding      = 3;
    writes[2].dstArrayElement = 0;
    writes[2].descriptorCount = static_cast<uint32_t>(textureInfos.size());
    writes[2].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo      = textureInfos.data();

    const uint32_t writeCount = textureInfos.empty() ? 2u : 3u;
    vkUpdateDescriptorSets(_Context.GetDevice()->GetVKDevice(), writeCount, writes, 0, nullptr);
}

void VulkanPathTracer::OnResize()
{
    // HandleWindowResize already waited for the device to go idle, so the old images are safe to drop.
    CreateOutputImages();
    UpdateOutputDescriptors();
    // The display pipeline uses dynamic viewport/scissor and the swapchain render pass is format-only,
    // so neither needs rebuilding. The RT pass's grid size is passed per frame.
}

void VulkanPathTracer::ResetAccumulation()
{
    _AccumulatedFrames = 0;
}

bool VulkanPathTracer::HasCameraMoved()
{
    // Exact compare is fine: with no input the camera produces bit-identical matrices frame to frame.
    const glm::mat4 viewProjection = _Camera->GetProjectionMatrix() * _Camera->GetViewMatrix();
    const bool      moved          = viewProjection != _LastViewProjection;
    _LastViewProjection            = viewProjection;
    return moved;
}

void VulkanPathTracer::RenderFrame(float InDeltaTime)
{
    _DeltaTime           = InDeltaTime;
    const uint32_t frame = GFrameSync.CurrentBufferIndex;
    VkCommandBuffer cmd  = _CmdBuffers[frame];

    // Anything that changes what the camera sees restarts the average: the camera, or an object moving or
    // changing emission. (While something keeps moving, e.g. spinning, every frame is a fresh 1-sample image.)
    if (HasCameraMoved())
    {
        ResetAccumulation();
    }
    if (UpdateObjects(InDeltaTime))
    {
        ResetAccumulation();
    }
    if (_Lights)
    {
        _Lights->Update(frame); // this frame's copy of the light tables, before recording reads their addresses
    }

    CommandBuffer::BeginRecording(cmd);

    if (_TLAS && _TLASDirty)
    {
        _TLAS->RecordBuild(cmd, frame, MakeInstances());
        _TLASDirty = false;
    }

    RecordTracePass(cmd);

    // Read-after-write: the bloom (compute) and the display pass (fragment) read what the trace pass wrote. Unlike
    // write-after-read, this needs a *memory* dependency (srcAccess = the write, dstAccess = the read) so caches get
    // flushed/invalidated.
    GlobalBarrier(cmd, kTraceStages, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

    const bool bloom = _ViewMode == ViewMode::ScenePathTraced && _BloomIntensity > 0.0f;
    if (bloom)
    {
        _Bloom->Record(cmd, _BloomRadius);
    }
    _DisplayParams.BloomIntensity = bloom ? _BloomIntensity : 0.0f;

    RecordDisplayPass(cmd);

    CommandBuffer::EndRecording(cmd);

    _AccumulatedFrames++;
    _FrameIndex++;
}

void VulkanPathTracer::RecordTracePass(VkCommandBuffer InCmd)
{
    if (_OutputNeedsLayoutInit)
    {
        // Contents are undefined after this, which is fine: _AccumulatedFrames is 0 for new images, so the shaders
        // overwrite instead of reading.
        InitialiseToGeneral(InCmd, _OutputImage->GetVKImage());
        InitialiseToGeneral(InCmd, _EmissionImage->GetVKImage());
        _OutputNeedsLayoutInit = false;
    }
    else
    {
        // The trace pass is read-modify-write on the output and emission images, so this barrier covers:
        //  - write-after-read against last frame's display pass and bloom (execution dependency only), and
        //  - read-after-write against last frame's trace pass: we imageLoad the averages it wrote. That needs a
        //    memory dependency, so the write is in srcAccess and the read in dstAccess.
        GlobalBarrier(
            InCmd,
            kTraceStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT,
            kTraceStages,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }

    // ── Camera -> what the shader needs to build one ray per pixel ──
    TracePushConstants params;

    // The view matrix maps world -> camera; its inverse maps camera -> world. Its columns are exactly what
    // the shader wants: column 3 is the camera position (ray origin), the upper 3x3 rotates camera-space
    // directions into world space.
    params.CameraToWorld = glm::inverse(_Camera->GetViewMatrix());

    // glm::perspective puts 1 / tan(fovY / 2) in [1][1]. Horizontal extent comes from the output image's
    // aspect rather than the camera's stored one, so pixels stay square whatever size the window is.
    const float tanHalfFovY = 1.0f / std::abs(_Camera->GetProjectionMatrix()[1][1]);
    const float aspect      = static_cast<float>(_OutputExtent.width) / static_cast<float>(_OutputExtent.height);
    params.TanHalfFov       = { tanHalfFovY * aspect, tanHalfFovY };

    // ── Accumulation state ──
    params.FrameIndex  = _FrameIndex;
    params.SampleCount = _AccumulatedFrames;
    params.MaxBounces  = static_cast<uint32_t>(_MaxBounces);
    params.ViewMode    = static_cast<uint32_t>(_ViewMode);

    // ── Lighting ──
    // The sun's disc: half-angle r. Its solid angle 2*pi*(1 - cos r) is computed as 4*pi*sin^2(r/2) in double,
    // because for the real sun 1 - cos r is ~1e-5, where float subtraction would lose most of the digits.
    const double    sunRadius     = glm::radians(static_cast<double>(_SunAngularDiameterDeg) * 0.5);
    const double    sunSolidAngle = 4.0 * glm::pi<double>() * std::sin(sunRadius * 0.5) * std::sin(sunRadius * 0.5);
    const glm::vec3 towardsSun    = glm::dot(_SunDirection, _SunDirection) > 0.0f ? glm::normalize(_SunDirection) : glm::vec3(0.0f, 1.0f, 0.0f);
    params.SkyIntensity           = _SkyIntensity;
    params.FireflyClamp           = _FireflyClamp;
    params.SunDirection           = glm::vec4(towardsSun, static_cast<float>(std::cos(sunRadius)));
    params.SunIrradiance          = glm::vec4(_SunColor * _SunIntensity, static_cast<float>(sunSolidAngle));
    params.IndirectMinRoughness   = _IndirectMinRoughness;

    // ── Emitters: this frame's light tables ──
    if (_Lights)
    {
        const uint32_t frame         = GFrameSync.CurrentBufferIndex;
        params.InstanceRecords       = _Lights->GetInstanceRecords(frame);
        params.EmissiveInstances     = _Lights->GetEmissiveInstances(frame);
        params.EmissiveTriangles     = _Lights->GetEmissiveTriangles();
        params.EmissiveInstanceCount = _Lights->GetActiveLightCount();
    }

    if (_ViewMode == ViewMode::CornellReference)
    {
        // One compute invocation per pixel, in 8x8 groups.
        _CornellPass->Bind(InCmd);
        _CornellPass->BindDescriptorSet(InCmd, _OutputSet);
        _CornellPass->PushConstants(InCmd, params);
        _CornellPass->DispatchForExtent(InCmd, _OutputExtent.width, _OutputExtent.height);
    }
    else
    {
        ENSURE(_TLAS != nullptr && _Lights != nullptr, "Scene views need a TLAS: SetScene must run before the first frame.");

        // One raygen invocation per pixel; the SBT decides which miss/hit shaders its ray runs.
        _ScenePass->Bind(InCmd);
        _ScenePass->BindDescriptorSet(InCmd, _SceneSet);
        _ScenePass->PushConstants(InCmd, params);
        _ScenePass->TraceRays(InCmd, _OutputExtent.width, _OutputExtent.height);
    }
}

void VulkanPathTracer::RecordDisplayPass(VkCommandBuffer InCmd)
{
    _SwapchainRenderPass->Begin(InCmd, *_SwapchainFramebuffers[_CurrentSwapchainImageIndex], "Path Tracer Display");

    CommandBuffer::BindPipeline(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _DisplayPipeline);
    vkCmdSetViewport(InCmd, 0, 1, &_DynamicViewport);
    vkCmdSetScissor(InCmd, 0, 1, &_DynamicScissor);
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, _DisplayPipeline->GetPipelineLayout(), 0, 1, &_OutputSet, 0, nullptr);
    CommandBuffer::PushConstants(
        InCmd, _DisplayPipeline->GetPipelineLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(DisplayPushConstants), &_DisplayParams);
    vkCmdDraw(InCmd, 3, 1, 0, 0); // fullscreen triangle, positions generated from gl_VertexIndex

    // ImGui runs mid-recording, so it only changes CPU-side state (settings, object transforms). Those take effect
    // next frame, when UpdateObjects notices them.
    DrawImGuiPanel();
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), InCmd);

    _SwapchainRenderPass->End(InCmd);
}

void VulkanPathTracer::DrawObjectControls()
{
    // Edits apply to the scene objects themselves; UpdateObjects notices them next frame (TLAS rebuild, restart).
    for (size_t i = 0; i < _TracedObjects.size(); i++)
    {
        TracedObject&     traced = _TracedObjects[i];
        StaticMeshObject& object = *traced.Object;

        ImGui::PushID(static_cast<int>(i));
        if (ImGui::TreeNode(object.GetName().c_str()))
        {
            glm::vec3 position = object.GetPosition();
            if (ImGui::DragFloat3("Position", &position.x, 0.01f))
            {
                object.SetPosition(position);
            }

            glm::vec3 rotation = object.GetRotation();
            if (ImGui::DragFloat3("Rotation (deg)", &rotation.x, 0.5f))
            {
                object.SetRotation(rotation);
            }

            // Sponza is scaled 0.005 and the helmet 0.7: a step relative to the current scale suits both.
            glm::vec3   scale     = object.GetScale();
            const float scaleStep = 0.005f * std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z), 1e-4f });
            if (ImGui::DragFloat3("Scale", &scale.x, scaleStep, 1e-5f, 1000.0f))
            {
                object.SetScale(glm::max(scale, glm::vec3(1e-5f)));
            }

            ImGui::DragFloat("Spin (deg/s)", &traced.SpinDegreesPerSecond, 1.0f, -720.0f, 720.0f);

            if (traced.IsEmissiveObject)
            {
                glm::vec3 color    = object.GetEmissionColor();
                float     strength = object.GetEmissionStrength();
                bool      edited   = ImGui::ColorEdit3("Emission colour", &color.x);
                edited |= ImGui::DragFloat("Emission strength", &strength, 0.1f, 0.0f, 1000.0f);
                if (edited)
                {
                    object.SetEmission(color, strength);
                }
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

void VulkanPathTracer::DrawImGuiPanel()
{
    ImGui::Begin("Path Tracer");

    ImGui::Text("GPU: %s", _Context.GetPhysicalDevice()->GetVKProperties().deviceName);
    ImGui::Text("Output: %u x %u RGBA32F", _OutputExtent.width, _OutputExtent.height);

    if (ImGui::CollapsingHeader("Ray tracing limits"))
    {
        const auto& pipeline = _RTContext.PipelineProperties;
        const auto& as       = _RTContext.ASProperties;
        ImGui::Text("shaderGroupHandleSize      : %u", pipeline.shaderGroupHandleSize);
        ImGui::Text("shaderGroupHandleAlignment : %u", pipeline.shaderGroupHandleAlignment);
        ImGui::Text("shaderGroupBaseAlignment   : %u", pipeline.shaderGroupBaseAlignment);
        ImGui::Text("maxRayRecursionDepth       : %u", pipeline.maxRayRecursionDepth);
        ImGui::Text("maxRayDispatchInvocations  : %u", pipeline.maxRayDispatchInvocationCount);
        ImGui::Text("AS scratch alignment       : %u", as.minAccelerationStructureScratchOffsetAlignment);
        ImGui::Text("maxGeometryCount (per BLAS): %llu", static_cast<unsigned long long>(as.maxGeometryCount));
        ImGui::Text("maxInstanceCount (per TLAS): %llu", static_cast<unsigned long long>(as.maxInstanceCount));
    }

    if (ImGui::CollapsingHeader("Path tracing", ImGuiTreeNodeFlags_DefaultOpen))
    {
        // Index = ViewMode value.
        int         view    = static_cast<int>(_ViewMode);
        const char* views[] = {
            "Cornell box (compute reference)",
            "Scene: path traced",
            "Scene: base colour",
            "Scene: shading normals",
            "Scene: geometric normals",
            "Scene: roughness (G) / metallic (B)",
            "Scene: mesh IDs",
        };
        if (ImGui::Combo("View", &view, views, IM_ARRAYSIZE(views)))
        {
            _ViewMode = static_cast<ViewMode>(view);
            ResetAccumulation();
        }

        ImGui::Text("Samples per pixel: %u", _AccumulatedFrames);

        // Anything that changes the image the average converges to restarts the accumulation.
        bool changed = false;
        if (_ViewMode == ViewMode::CornellReference || _ViewMode == ViewMode::ScenePathTraced)
        {
            changed |= ImGui::SliderInt("Max bounces", &_MaxBounces, 0, 16);
        }

        if (_ViewMode == ViewMode::ScenePathTraced)
        {
            changed |= ImGui::DragFloat("Sky intensity", &_SkyIntensity, 0.01f, 0.0f, 20.0f);
            changed |= ImGui::DragFloat("Sun intensity", &_SunIntensity, 0.1f, 0.0f, 200.0f);
            changed |= ImGui::ColorEdit3("Sun colour", &_SunColor.x);
            changed |= ImGui::SliderFloat("Sun size (deg)", &_SunAngularDiameterDeg, 0.0f, 10.0f);
            changed |= ImGui::DragFloat3("Towards sun", &_SunDirection.x, 0.01f, -1.0f, 1.0f);
            changed |= ImGui::SliderFloat("Indirect min roughness (0 = off)", &_IndirectMinRoughness, 0.0f, 1.0f);
            changed |= ImGui::DragFloat("Firefly clamp (0 = off)", &_FireflyClamp, 0.1f, 0.0f, 1000.0f);

            // Bloom is applied after accumulation, so changing it doesn't restart anything.
            ImGui::DragFloat("Bloom intensity", &_BloomIntensity, 0.001f, 0.0f, 2.0f);
            ImGui::DragFloat("Bloom radius", &_BloomRadius, 0.01f, 0.1f, 4.0f);
        }
        else if (_ViewMode != ViewMode::CornellReference)
        {
            ImGui::TextDisabled("Debug colours: set Tonemapper to None to see them unaltered.");
        }

        if (_ViewMode != ViewMode::CornellReference)
        {
            ImGui::Text(
                "Scene: %zu objects, %zu BLASes, %u meshes, %zu textures", _TracedObjects.size(), _BLASes.size(), _GeometryCount, _SceneTextures.size());
            if (_Lights)
            {
                ImGui::Text(
                    "Lights: %zu emissive objects, %zu triangles (%u emitting now)",
                    _Lights->GetLightObjectCount(),
                    _Lights->GetTriangleCount(),
                    _Lights->GetActiveLightCount());
            }
        }

        if (changed || ImGui::Button("Reset accumulation"))
        {
            ResetAccumulation();
        }
    }

    if (_ViewMode != ViewMode::CornellReference && ImGui::CollapsingHeader("Objects"))
    {
        DrawObjectControls();
    }

    ImGui::Separator();
    ImGui::DragFloat("Exposure", &_DisplayParams.Exposure, 0.01f, 0.0f, 32.0f);

    int         tonemapper    = static_cast<int>(_DisplayParams.Tonemapper);
    const char* tonemappers[] = { "None (clamp)", "ACES (fitted)" };
    if (ImGui::Combo("Tonemapper", &tonemapper, tonemappers, IM_ARRAYSIZE(tonemappers)))
    {
        _DisplayParams.Tonemapper = static_cast<uint32_t>(tonemapper);
    }

    ImGui::Text("%.3f ms/frame (%.1f FPS)", 1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
    ImGui::End();
}

void VulkanPathTracer::Cleanup()
{
    vkDeviceWaitIdle(_Context.GetDevice()->GetVKDevice());

    _DisplayPipeline.reset();
    _ScenePass.reset();
    _CornellPass.reset();
    _Bloom.reset();

    // Acceleration structures before _RTContext goes (it's a member, so it outlives these anyway).
    _TLAS.reset();
    _BLASes.clear();
    _Lights.reset();
    _GeometryTable.reset();
    _TracedObjects.clear();
    _SceneTextures.clear(); // the models own the images; we only drop our references
    vkDestroySampler(_Context.GetDevice()->GetVKDevice(), _TextureSampler, nullptr);
    _TextureSampler = VK_NULL_HANDLE;

    _SceneSetLayout.reset();
    _OutputSetLayout.reset();
    _SceneSet  = VK_NULL_HANDLE; // freed with the pool
    _OutputSet = VK_NULL_HANDLE;
    _DescriptorPool.reset();
    _EmissionImage.reset();
    _OutputImage.reset();

    // Command buffers + ImGui
    VulkanRendererBase::Cleanup();
}
