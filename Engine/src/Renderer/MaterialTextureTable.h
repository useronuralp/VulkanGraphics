#pragma once
#include "core.h"

#include <unordered_map>
#include <vulkan/vulkan.h>

class Image;
class Mesh;

// -------------------------------------------------------------------------------------------------
// MaterialTextureTable
// -------------------------------------------------------------------------------------------------
// The scene's bindless material textures, for both renderers: every distinct texture of the meshes added, once each,
// in the order first seen, and for each mesh the indices of its three textures in that list. The list is bound as one
// texture array (WriteDescriptors), and a mesh finds its textures by index: the rasterizer pushes them as push
// constants per draw, the path tracer stores them in its geometry table.
//
// Meshes share textures (a model's fallback textures, materials used by several meshes), so textures are deduplicated
// by image. Only references are kept: the models own the images.
// -------------------------------------------------------------------------------------------------
class MaterialTextureTable
{
   public:
    // Indices into GetTextures(). Laid out the way PBRShader.frag's push constant block expects them.
    struct MeshTextures
    {
        uint32_t Albedo;
        uint32_t Normal;
        uint32_t RoughnessMetallic;
    };

    // InCapacity: the size of the descriptor array the textures go into. Add ENSUREs the table stays within it.
    explicit MaterialTextureTable(uint32_t InCapacity);

    void Clear();

    // Adds the mesh's textures that aren't in the table yet and returns the indices of all three. Adding a mesh again
    // returns the same indices.
    const MeshTextures& Add(const Mesh& InMesh);
    // Null if InMesh was never added.
    const MeshTextures* Find(const Mesh& InMesh) const;

    const std::vector<Ref<Image>>& GetTextures() const;
    uint32_t                       GetCapacity() const;

    // Array elements 0..N-1 of binding InBinding in InSet, one per texture, all read through InSampler. The loader leaves
    // material textures in SHADER_READ_ONLY_OPTIMAL. The binding must be PARTIALLY_BOUND: elements past N stay unwritten.
    void WriteDescriptors(VkDescriptorSet InSet, uint32_t InBinding, VkSampler InSampler) const;

   private:
    uint32_t AddTexture(const Ref<Image>& InImage);

    uint32_t                                       _Capacity;
    std::vector<Ref<Image>>                        _Textures;
    std::unordered_map<const Image*, uint32_t>     _TextureIndices;
    std::unordered_map<const Mesh*, MeshTextures> _MeshTextures;
};
