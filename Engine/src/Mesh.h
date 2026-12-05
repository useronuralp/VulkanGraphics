#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class Image;

// glTF metallic-roughness constants for one mesh. Where a texture exists, glTF multiplies it by these; without
// one, these are the whole value. Read by the path tracer; the raster shaders use the textures alone.
struct MaterialParams
{
    enum class AlphaMode : uint32_t
    {
        Opaque = 0, // alpha ignored
        Mask   = 1, // alpha-tested: fully visible where alpha >= AlphaCutoff, invisible elsewhere (leaves, chains)
        Blend  = 2, // translucent; the path tracer treats it like Mask for now
    };

    glm::vec4 BaseColorFactor{ 1.0f };
    glm::vec3 EmissiveFactor{ 0.0f }; // already scaled by KHR_materials_emissive_strength when present
    float     MetallicFactor  = 1.0f;
    float     RoughnessFactor = 1.0f;
    AlphaMode Alpha           = AlphaMode::Opaque;
    float     AlphaCutoff     = 0.5f;
    bool      DoubleSided     = false;
};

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

    const MaterialParams& GetMaterialParams() const;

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
        const Ref<Image>&            InRoughnessMetallic,
        const MaterialParams&        InMaterialParams);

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

    MaterialParams _MaterialParams;

    friend class Model;
};