#pragma once
#include "core.h"

class Mesh;
class Model;
class DescriptorPool;
class DescriptorSetLayout;
class Image;

namespace MeshBinding
{
// PBR meshes have no binder here: the renderer writes their textures into one bindless array (see
// VulkanForwardRenderer::WritePBRMaterialTextures).
void BindSkybox(Mesh* InMesh, VkDescriptorSet InDescriptorSet, VkBuffer InGlobalUBO);
} // namespace MeshBinding
