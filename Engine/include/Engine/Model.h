#pragma once
#include "core.h"

#include <functional>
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
    LOAD_VERTEX_POSITIONS = (uint32_t(1) << 0),
    LOAD_NORMALS          = (uint32_t(1) << 1),
    LOAD_UV               = (uint32_t(1) << 2),
    LOAD_TANGENT          = (uint32_t(1) << 3),
    LOAD_BITANGENT        = (uint32_t(1) << 4),
    LOAD_ALL              = LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_UV | LOAD_TANGENT | LOAD_BITANGENT
};

inline LoadingFlags operator|(LoadingFlags a, LoadingFlags b)
{
    return static_cast<LoadingFlags>(static_cast<int>(a) | static_cast<int>(b));
}
inline LoadingFlags operator&(LoadingFlags a, LoadingFlags b)
{
    return static_cast<LoadingFlags>(static_cast<int>(a) & static_cast<int>(b));
}

// Where each attribute sits inside one interleaved vertex, counted in floats from the start of the vertex.
// -1 = the attribute isn't stored. Every mesh of a model shares one layout, in this order:
// [position][uv][normal][tangent][bitangent], each present only if its LoadingFlags bit was set.
struct VertexLayout
{
    uint32_t StrideFloats    = 0;
    int32_t  PositionOffset  = -1;
    int32_t  UVOffset        = -1;
    int32_t  NormalOffset    = -1;
    int32_t  TangentOffset   = -1;
    int32_t  BitangentOffset = -1;

    // The layout a model loaded with InFlags gets. NONE (-1, every bit set) means every attribute.
    static VertexLayout FromFlags(LoadingFlags InFlags);

    bool operator==(const VertexLayout& InOther) const
    {
        return StrideFloats == InOther.StrideFloats && PositionOffset == InOther.PositionOffset && UVOffset == InOther.UVOffset &&
               NormalOffset == InOther.NormalOffset && TangentOffset == InOther.TangentOffset && BitangentOffset == InOther.BitangentOffset;
    }
    bool operator!=(const VertexLayout& InOther) const
    {
        return !(*this == InOther);
    }
};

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

    const VertexLayout& GetVertexLayout() const;
    // Bytes per vertex in the VBO (GetVertexLayout().StrideFloats * sizeof(float)).
    uint32_t GetVertexStride() const;

    // Neither draw call binds descriptor sets: the caller binds what its pipeline needs.
    // Indexed, for models loaded from a file. InBeforeEachMesh, if given, runs right before each mesh's draw, e.g. to
    // push that mesh's material indices.
    void DrawGeometry(const VkCommandBuffer& InCmd, const std::function<void(const Mesh&)>& InBeforeEachMesh = nullptr);
    // Not indexed, for models built from a plain vertex array (skybox, debug cube): they have no index buffer.
    void Draw(const VkCommandBuffer& InCmd);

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

    VertexLayout _VertexLayout;
    std::string  _FullPath;
    std::string  _Directory;

    Ref<Image> _DefaultAlbedo;
    Ref<Image> _DefaultNormal;
    Ref<Image> _DefaultRoughnessMetallic;
};