#include "MaterialTextureTable.h"

#include "Device.h"
#include "EngineInternal.h"
#include "Image.h"
#include "Mesh.h"
#include "VulkanContext.h"

MaterialTextureTable::MaterialTextureTable(uint32_t InCapacity) : _Capacity(InCapacity)
{
}

void MaterialTextureTable::Clear()
{
    _Textures.clear();
    _TextureIndices.clear();
    _MeshTextures.clear();
}

const MaterialTextureTable::MeshTextures& MaterialTextureTable::Add(const Mesh& InMesh)
{
    if (auto found = _MeshTextures.find(&InMesh); found != _MeshTextures.end())
    {
        return found->second;
    }

    const MeshTextures textures{ AddTexture(InMesh.GetAlbedo()), AddTexture(InMesh.GetNormals()), AddTexture(InMesh.GetRoughnessMetallic()) };
    return _MeshTextures.emplace(&InMesh, textures).first->second;
}

const MaterialTextureTable::MeshTextures* MaterialTextureTable::Find(const Mesh& InMesh) const
{
    auto found = _MeshTextures.find(&InMesh);
    return found != _MeshTextures.end() ? &found->second : nullptr;
}

const std::vector<Ref<Image>>& MaterialTextureTable::GetTextures() const
{
    return _Textures;
}

uint32_t MaterialTextureTable::GetCapacity() const
{
    return _Capacity;
}

void MaterialTextureTable::WriteDescriptors(VkDescriptorSet InSet, uint32_t InBinding, VkSampler InSampler) const
{
    if (_Textures.empty())
    {
        return; // a write with descriptorCount 0 isn't allowed
    }

    std::vector<VkDescriptorImageInfo> infos;
    infos.reserve(_Textures.size());
    for (const Ref<Image>& texture : _Textures)
    {
        infos.push_back(VkDescriptorImageInfo{ InSampler, texture->GetImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL });
    }

    VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet          = InSet;
    write.dstBinding      = InBinding;
    write.dstArrayElement = 0;
    write.descriptorCount = static_cast<uint32_t>(infos.size());
    write.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo      = infos.data();
    vkUpdateDescriptorSets(EngineInternal::GetContext().GetDevice()->GetVKDevice(), 1, &write, 0, nullptr);
}

uint32_t MaterialTextureTable::AddTexture(const Ref<Image>& InImage)
{
    ENSURE(InImage != nullptr, "Every mesh needs its three material textures (the loader supplies fallbacks).");

    auto [entry, inserted] = _TextureIndices.try_emplace(InImage.get(), static_cast<uint32_t>(_Textures.size()));
    if (inserted)
    {
        ENSURE(_Textures.size() < _Capacity, "More distinct material textures than the bindless texture array holds.");
        _Textures.push_back(InImage);
    }
    return entry->second;
}
