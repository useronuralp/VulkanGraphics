#include "PathTracerBloom.h"

#include "CommandBuffer.h"
#include "ComputePipeline.h"
#include "DescriptorSet.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Image.h"
#include "VulkanContext.h"

#include <algorithm>

namespace
{
constexpr VkFormat kBloomFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // filterable and storable on every Vulkan GPU

struct UpsampleParams
{
    float Radius     = 1.0f;
    float Padding[3] = {};
};

// Every bloom pass reads what an earlier pass wrote: one global "compute writes -> compute reads" barrier between
// passes covers whichever images are involved (they all stay in GENERAL layout).
void ComputeToComputeBarrier(VkCommandBuffer InCmd)
{
    VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        InCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}
} // namespace

PathTracerBloom::PathTracerBloom(VulkanContext& InContext, const Ref<Image>& InSource, VkExtent2D InExtent)
    : _Context(InContext), _Device(InContext.GetDevice()->GetVKDevice())
{
    // ── The chain: level i is the output size halved i+1 times ──
    for (uint32_t level = 0; level < kLevels; level++)
    {
        const uint32_t width  = std::max(1u, InExtent.width >> (level + 1));
        const uint32_t height = std::max(1u, InExtent.height >> (level + 1));
        _Levels.push_back(make_s<Image>(
            width, height, kBloomFormat, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, ImageType::COLOR));
    }

    // Bilinear, clamped: the 13-tap and tent filters rely on hardware filtering between texels, and clamping keeps
    // the screen edges from wrapping light in from the opposite side.
    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter    = VK_FILTER_LINEAR;
    samplerInfo.minFilter    = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ENSURE(vkCreateSampler(_Device, &samplerInfo, nullptr, &_Sampler) == VK_SUCCESS, "Failed to create the bloom sampler.");

    InitialiseLevels();
    CreateDescriptorSets(InSource);

    // Both passes: read one image through the sampler (binding 0), write another as a storage image (binding 1).
    _Downsample = make_u<ComputePipeline>(
        _Context, ComputePipelineDesc{ .ShaderPath = "assets/shaders/ptBloomDownsampleCOMP.spv", .SetLayouts = { _SetLayout }, .GroupSize = { 8, 8 } });
    _Upsample = make_u<ComputePipeline>(
        _Context,
        ComputePipelineDesc{
            .ShaderPath       = "assets/shaders/ptBloomUpsampleCOMP.spv",
            .SetLayouts       = { _SetLayout },
            .PushConstantSize = sizeof(UpsampleParams),
            .GroupSize        = { 8, 8 },
        });
}

PathTracerBloom::~PathTracerBloom()
{
    // Caller guarantees the GPU is done with it (the path tracer waits for idle before recreating or cleaning up).
    vkDestroySampler(_Device, _Sampler, nullptr);
}

void PathTracerBloom::InitialiseLevels()
{
    // Fresh images are UNDEFINED. Move them to GENERAL once (storage writes need it, sampling allows it) and clear
    // them, so the display pass reads black, not garbage, until the first bloom runs (e.g. in the Cornell view).
    VkCommandPool   pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd  = VK_NULL_HANDLE;
    CommandBuffer::CreateCommandBufferPool(_Context._QueueFamilies.GraphicsFamily, pool);
    CommandBuffer::CreateCommandBuffer(cmd, pool);
    CommandBuffer::BeginRecording(cmd);

    VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    for (const Ref<Image>& level : _Levels)
    {
        VkImageMemoryBarrier toGeneral{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        toGeneral.srcAccessMask       = 0;
        toGeneral.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
        toGeneral.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
        toGeneral.newLayout           = VK_IMAGE_LAYOUT_GENERAL;
        toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.image               = level->GetVKImage();
        toGeneral.subresourceRange    = range;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);

        const VkClearColorValue black{};
        vkCmdClearColorImage(cmd, level->GetVKImage(), VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
    }

    // Make the clears visible to whatever reads the levels later (waiting for the queue only covers execution).
    VkMemoryBarrier cleared{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    cleared.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    cleared.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &cleared, 0, nullptr, 0, nullptr);

    CommandBuffer::EndRecording(cmd);
    CommandBuffer::Submit(cmd, _Context.GetDevice()->GetGraphicsQueue());
    CommandBuffer::FreeCommandBuffer(cmd, pool, _Context.GetDevice()->GetGraphicsQueue()); // waits for the queue to go idle
    CommandBuffer::DestroyCommandPool(pool);
}

void PathTracerBloom::CreateDescriptorSets(const Ref<Image>& InSource)
{
    _SetLayout = make_s<DescriptorSetLayout>(std::vector<DescriptorBinding>{
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    });

    constexpr uint32_t setCount = kLevels + (kLevels - 1);
    _Pool                       = make_s<DescriptorPool>(
        setCount,
        std::vector<VkDescriptorPoolSize>{
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, setCount },
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, setCount },
        });

    auto makeSet = [&](const Ref<Image>& InRead, const Ref<Image>& InWrite)
    {
        VkDescriptorSetAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        allocInfo.descriptorPool     = _Pool->GetDescriptorPool();
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts        = &_SetLayout->GetDescriptorLayout();
        VkDescriptorSet set          = VK_NULL_HANDLE;
        ENSURE(vkAllocateDescriptorSets(_Device, &allocInfo, &set) == VK_SUCCESS, "Failed to allocate a bloom descriptor set.");

        const VkDescriptorImageInfo readInfo{ _Sampler, InRead->GetImageView(), VK_IMAGE_LAYOUT_GENERAL };
        const VkDescriptorImageInfo writeInfo{ VK_NULL_HANDLE, InWrite->GetImageView(), VK_IMAGE_LAYOUT_GENERAL };

        VkWriteDescriptorSet writes[2]{};
        writes[0]                 = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[0].dstSet          = set;
        writes[0].dstBinding      = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo      = &readInfo;
        writes[1]                 = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[1].dstSet          = set;
        writes[1].dstBinding      = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo      = &writeInfo;
        vkUpdateDescriptorSets(_Device, 2, writes, 0, nullptr);
        return set;
    };

    for (uint32_t level = 0; level < kLevels; level++)
    {
        _DownSets[level] = makeSet(level == 0 ? InSource : _Levels[level - 1], _Levels[level]);
    }
    for (uint32_t level = 0; level + 1 < kLevels; level++)
    {
        _UpSets[level] = makeSet(_Levels[level + 1], _Levels[level]);
    }
}

void PathTracerBloom::Record(VkCommandBuffer InCmd, float InRadius)
{
    // Wait for: the trace pass writing the source, and last frame's display pass reading level 0 (which the
    // first downsample is about to overwrite).
    VkMemoryBarrier begin{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    begin.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    begin.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(
        InCmd,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &begin, 0, nullptr, 0, nullptr);

    // ── Down: source -> level 0 -> level 1 -> ... ──
    _Downsample->Bind(InCmd);
    for (uint32_t level = 0; level < kLevels; level++)
    {
        _Downsample->BindDescriptorSet(InCmd, _DownSets[level]);
        _Downsample->DispatchForExtent(InCmd, _Levels[level]->GetWidth(), _Levels[level]->GetHeight());
        ComputeToComputeBarrier(InCmd);
    }

    // ── Up: the smallest level is added into the one above it, and so on back up to level 0 ──
    UpsampleParams params;
    params.Radius = InRadius;
    _Upsample->Bind(InCmd);
    _Upsample->PushConstants(InCmd, params);
    for (int level = static_cast<int>(kLevels) - 2; level >= 0; level--)
    {
        _Upsample->BindDescriptorSet(InCmd, _UpSets[level]);
        _Upsample->DispatchForExtent(InCmd, _Levels[level]->GetWidth(), _Levels[level]->GetHeight());
        ComputeToComputeBarrier(InCmd);
    }

    // The display pass samples level 0.
    VkMemoryBarrier end{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    end.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    end.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(
        InCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &end, 0, nullptr, 0, nullptr);
}
