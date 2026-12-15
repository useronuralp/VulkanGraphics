#include "DescriptorSet.h"
#include "Device.h"
#include "EngineInternal.h"
#include "Image.h"
#include "Mesh.h"
#include "MeshBindingHelper.h"
#include "Utils.h"

#include <vulkan/vulkan.h>

// TODO: We can likely get rid of this helper now.
namespace MeshBinding
{
void BindSkybox(Mesh* InMesh, VkDescriptorSet InDescriptorSet, VkBuffer InGlobalUBO)
{
    // Binding 0: UBO (view matrix)
    Utils::UpdateDescriptorSet(InDescriptorSet, InGlobalUBO, sizeof(glm::mat4), sizeof(glm::mat4), 0);

    // Binding 1: Cubemap sampler
    VkSampler sampler = Utils::CreateCubemapSampler();
    Utils::UpdateDescriptorSet(InDescriptorSet, sampler, InMesh->GetCubemapTexture()->GetImageView(), 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    InMesh->AddSampler(sampler);
}
} // namespace MeshBinding