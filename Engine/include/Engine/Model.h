#pragma once
#include "core.h"

#include <vulkan/vulkan.h>

class Mesh;
class Image;
class VertexBuffer;
class IndexBuffer;
struct aiMaterial;
struct aiMesh;
struct aiNode;
struct aiScene;
enum aiTextureType;

enum LoadingFlags
{
    NONE                  = -1,
    LOAD_VERTEX_POSITIONS = (uint32_t(1) << 0),
    LOAD_NORMALS          = (uint32_t(1) << 1),
    LOAD_UV               = (uint32_t(1) << 2),
    LOAD_TANGENT          = (uint32_t(1) << 3),
    LOAD_BITANGENT        = (uint32_t(1) << 4),
};

inline LoadingFlags operator|(LoadingFlags a, LoadingFlags b)
{
    return static_cast<LoadingFlags>(static_cast<int>(a) | static_cast<int>(b));
}
inline LoadingFlags operator&(LoadingFlags a, LoadingFlags b)
{
    return static_cast<LoadingFlags>(static_cast<int>(a) & static_cast<int>(b));
}

class Model
{
   public:
    Model() = default;
    ~Model();

    Model(const std::string& InPath, LoadingFlags InFlags);
    // Positions only (3 floats per vertex). InFloatCount counts floats, not vertices.
    Model(const float* InVertices, uint32_t InFloatCount, const Ref<Image>& InTexture = nullptr);

    const std::vector<Mesh*>&   GetMeshes() const;
    int                         GetMeshCount() const;
    const Unique<VertexBuffer>& GetVBO() const;
    const Unique<IndexBuffer>&  GetIBO() const;

    // Bytes per vertex in the VBO. Every mesh of a model shares one interleaved layout, position first:
    // [position][uv][normal][tangent][bitangent], each present only if its LoadingFlags bit was set.
    uint32_t GetVertexStride() const;

    void DrawIndexed(const VkCommandBuffer& InCmd, const VkPipelineLayout& InLayout);
    void Draw(const VkCommandBuffer& InCmd, const VkPipelineLayout& InLayout);

   private:
    void       ProcessNode(aiNode* InNode, const aiScene* InScene);
    Mesh*      ProcessMesh(aiMesh* InMesh, const aiScene* InScene);
    Ref<Image> LoadMaterialTextures(aiMaterial* InMat, aiTextureType InType, std::vector<Ref<Image>>& InCache);

    std::vector<Mesh*> _Meshes;
    LoadingFlags       _Flags;

    std::vector<Ref<Image>> _AlbedoCache;
    std::vector<Ref<Image>> _NormalsCache;
    std::vector<Ref<Image>> _RoughnessMetallicCache;

    Unique<VertexBuffer> _VBO = nullptr;
    Unique<IndexBuffer>  _IBO = nullptr;

    uint32_t    _VertexStride = 0;
    std::string _FullPath;
    std::string _Directory;

    Ref<Image> _DefaultAlbedo;
    Ref<Image> _DefaultNormal;
    Ref<Image> _DefaultRoughnessMetallic;
};