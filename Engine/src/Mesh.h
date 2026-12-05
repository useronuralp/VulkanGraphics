#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class Image;
class Mesh
{
   public:
    const std::vector<float>&    GetVertices() const;
    const std::vector<uint32_t>& GetIndices() const;

    // A vertex is several interleaved floats (the layout is Model's, see Model::GetVertexStride), so:
    //   GetFloatCount() == GetVertexCount() * Model::GetVertexStride() / sizeof(float)
    size_t GetVertexCount() const;
    size_t GetFloatCount() const;
    size_t GetIndexCount() const;

    // Texture access
    Ref<Image> GetAlbedo() const;
    Ref<Image> GetNormals() const;
    Ref<Image> GetRoughnessMetallic() const;
    Ref<Image> GetCubemapTexture() const;

    // Descriptor set — created externally by MeshBinding
    void                   SetDescriptorSet(VkDescriptorSet InSet);
    const VkDescriptorSet& GetDescriptorSet() const;

    // Samplers — created externally, stored here for lifetime management
    void                          AddSampler(VkSampler InSampler);
    const std::vector<VkSampler>& GetSamplers() const;

   private:
    Mesh() = default;

    // Model owns the vertex layout, so it tells the mesh how many vertices its floats make up.
    Mesh(
        const std::vector<float>&    InVertices,
        size_t                       InVertexCount,
        const std::vector<uint32_t>& InIndices,
        const Ref<Image>&            InDiffuse,
        const Ref<Image>&            InNormal,
        const Ref<Image>&            InRoughnessMetallic);

    Mesh(const float* InVertices, uint32_t InFloatCount, size_t InVertexCount, const Ref<Image>& InTexture = nullptr);

    ~Mesh();

    VkDescriptorSet        _DescriptorSet = VK_NULL_HANDLE;
    std::vector<VkSampler> _Samplers;

    std::vector<float>    _Vertices; // interleaved floats, not vertices
    std::vector<uint32_t> _Indices;
    size_t                _VertexCount = 0;

    Ref<Image> _Albedo            = nullptr;
    Ref<Image> _Normals           = nullptr;
    Ref<Image> _RoughnessMetallic = nullptr;
    Ref<Image> _CubemapTexture    = nullptr;

    friend class Model;
};