#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class ComputePipeline;
class DescriptorPool;
class DescriptorSetLayout;
class Image;
class VulkanContext;

// -------------------------------------------------------------------------------------------------
// PathTracerBloom
// -------------------------------------------------------------------------------------------------
// The glow around emissive objects: a blurred copy of what the camera sees of emissive surfaces, which the
// display pass adds on top of the image. Only emission feeds it, so sunlit stone and the sky don't glow.
//
// "Dual filter" bloom (Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", 2014):
//   down: halve the resolution kLevels times. Each step is a 13-tap filter that averages a 4x4 area smoothly,
//         so nothing flickers as bright pixels move.
//   up:   walk back up; each level adds a soft (3x3 tent) upscale of the level below it to itself.
// The low-resolution levels make a wide blur almost free, and summing all of them gives the glow a bright core
// with a wide, soft tail. All compute; the result is level 0 (half resolution), which the display pass samples
// with bilinear filtering.
//
// Created for one output size; the path tracer recreates it on resize.
// -------------------------------------------------------------------------------------------------
class PathTracerBloom
{
   public:
    static constexpr uint32_t kLevels = 6;

    // InSource: the emission image written by ptScene.rgen (full resolution, RGBA16F, GENERAL layout).
    PathTracerBloom(VulkanContext& InContext, const Ref<Image>& InSource, VkExtent2D InExtent);
    ~PathTracerBloom();

    PathTracerBloom(const PathTracerBloom&)            = delete;
    PathTracerBloom& operator=(const PathTracerBloom&) = delete;

    // Records the whole chain. InRadius scales the upsample filter's footprint (1 = one texel of the level below).
    // Expects the source written by earlier work in the same command buffer; makes the result readable by
    // fragment shaders when done.
    void Record(VkCommandBuffer InCmd, float InRadius);

    // Level 0: what the display pass samples. In GENERAL layout, cleared to black until the first Record.
    const Ref<Image>& GetResult() const
    {
        return _Levels[0];
    }
    VkSampler GetSampler() const
    {
        return _Sampler;
    }

   private:
    void InitialiseLevels();
    void CreateDescriptorSets(const Ref<Image>& InSource);

    VulkanContext&           _Context;
    VkDevice                 _Device  = VK_NULL_HANDLE;
    VkSampler                _Sampler = VK_NULL_HANDLE;
    std::vector<Ref<Image>>  _Levels; // [0] = half resolution, each next one half of that
    Ref<DescriptorSetLayout> _SetLayout;
    Ref<DescriptorPool>      _Pool;
    VkDescriptorSet          _DownSets[kLevels]{};     // [i]: source (or level i-1) -> level i
    VkDescriptorSet          _UpSets[kLevels - 1]{};   // [i]: level i+1 -> added into level i
    Unique<ComputePipeline>  _Downsample;
    Unique<ComputePipeline>  _Upsample;
};
