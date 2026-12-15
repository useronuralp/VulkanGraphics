#include "Buffer.h"
#include "Image.h"
#include "Mesh.h"
#include "Model.h"

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <cstring>
#include <vulkan/vulkan.h>

namespace
{
// Must mirror the order and sizes ProcessMesh writes attributes in; ProcessMesh ENSUREs that it does.
// NONE (-1) has every bit set, so it means "load everything" here as well, matching what ProcessMesh writes for it.
VertexLayout VertexLayoutFor(LoadingFlags InFlags)
{
    VertexLayout layout;
    auto         place = [&](LoadingFlags InAttribute, uint32_t InFloats, int32_t& OutOffset)
    {
        if (InFlags & InAttribute)
        {
            OutOffset = static_cast<int32_t>(layout.StrideFloats);
            layout.StrideFloats += InFloats;
        }
    };
    place(LOAD_VERTEX_POSITIONS, 3, layout.PositionOffset);
    place(LOAD_UV, 2, layout.UVOffset);
    place(LOAD_NORMALS, 3, layout.NormalOffset);
    place(LOAD_TANGENT, 3, layout.TangentOffset);
    place(LOAD_BITANGENT, 3, layout.BitangentOffset);
    return layout;
}

// glTF metallic-roughness constants. The raster renderer ignores these (its shaders read textures only); the path
// tracer multiplies its texture lookups by them, as glTF specifies.
MaterialParams ReadMaterialParams(const aiMaterial* InMaterial)
{
    MaterialParams params;

    aiColor4D baseColor;
    if (InMaterial->Get(AI_MATKEY_BASE_COLOR, baseColor) == AI_SUCCESS || InMaterial->Get(AI_MATKEY_COLOR_DIFFUSE, baseColor) == AI_SUCCESS)
    {
        params.BaseColorFactor = { baseColor.r, baseColor.g, baseColor.b, baseColor.a };
    }

    // Assimp always writes the metallic factor for glTF (default 1). A format without one isn't metallic-roughness
    // at all, so treat it as a plain dielectric.
    float value           = 0.0f;
    params.MetallicFactor = InMaterial->Get(AI_MATKEY_METALLIC_FACTOR, value) == AI_SUCCESS ? value : 0.0f;
    if (InMaterial->Get(AI_MATKEY_ROUGHNESS_FACTOR, value) == AI_SUCCESS)
    {
        params.RoughnessFactor = value;
    }

    aiColor3D emissive;
    if (InMaterial->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
    {
        params.EmissiveFactor = { emissive.r, emissive.g, emissive.b };
    }
    if (InMaterial->Get(AI_MATKEY_EMISSIVE_INTENSITY, value) == AI_SUCCESS) // KHR_materials_emissive_strength
    {
        params.EmissiveFactor *= value;
    }

    aiString alphaMode;
    if (InMaterial->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS)
    {
        if (std::strcmp(alphaMode.C_Str(), "MASK") == 0)
        {
            params.Alpha = MaterialParams::AlphaMode::Mask;
        }
        else if (std::strcmp(alphaMode.C_Str(), "BLEND") == 0)
        {
            params.Alpha = MaterialParams::AlphaMode::Blend;
        }
    }
    if (InMaterial->Get(AI_MATKEY_GLTF_ALPHACUTOFF, value) == AI_SUCCESS)
    {
        params.AlphaCutoff = value;
    }

    int twoSided = 0;
    if (InMaterial->Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS)
    {
        params.DoubleSided = twoSided != 0;
    }
    return params;
}
} // namespace

Model::Model(const std::string& InPath, LoadingFlags InFlags) : _FullPath(InPath), _Flags(InFlags), _VertexLayout(VertexLayoutFor(InFlags))
{
    _DefaultAlbedo            = make_s<Image>(std::vector{ (std::string(SOLUTION_DIR) + "Engine/assets/textures/Magenta_ERROR.png") }, VK_FORMAT_R8G8B8A8_SRGB);
    _DefaultNormal            = make_s<Image>(std::vector{ (std::string(SOLUTION_DIR) + "Engine/assets/textures/NormalMAP_ERROR.png") }, VK_FORMAT_R8G8B8A8_UNORM);
    _DefaultRoughnessMetallic = make_s<Image>(std::vector{ (std::string(SOLUTION_DIR) + "Engine/assets/textures/White_Texture.png") }, VK_FORMAT_R8G8B8A8_SRGB);

    _Directory                = _FullPath.substr(0, _FullPath.find_last_of("\\/"));

    Assimp::Importer importer;
    const aiScene*   scene = importer.ReadFile(_FullPath, aiProcess_Triangulate | aiProcess_FlipUVs | aiProcess_CalcTangentSpace | aiProcess_GenSmoothNormals);

    ENSURE(scene && ~scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE && scene->mRootNode, importer.GetErrorString());

    ProcessNode(scene->mRootNode, scene);

    std::vector<float>    verticesAll;
    std::vector<uint32_t> indicesAll;

    for (const auto* mesh : _Meshes)
    {
        for (const auto& data : mesh->GetIndices())
        {
            indicesAll.push_back(data);
        }

        for (const auto& data : mesh->GetVertices())
        {
            verticesAll.push_back(data);
        }
    }

    _VBO = std::make_unique<VertexBuffer>(verticesAll);
    _IBO = std::make_unique<IndexBuffer>(indicesAll);
}

Model::Model(const float* InVertices, uint32_t InFloatCount, const Ref<Image>& InTexture)
    : _Flags(NONE), _VertexLayout{ .StrideFloats = 3, .PositionOffset = 0 }, _FullPath("No path. Not loaded from a file")
{
    _Meshes.emplace_back(new Mesh(InVertices, InFloatCount, InFloatCount / _VertexLayout.StrideFloats, InTexture));
    _VBO = std::make_unique<VertexBuffer>(_Meshes[0]->GetVertices());
}

Model::~Model()
{
    for (auto* mesh : _Meshes)
    {
        delete mesh;
    }
}

void Model::ProcessNode(aiNode* InNode, const aiScene* InScene)
{
    for (unsigned int i = 0; i < InNode->mNumMeshes; i++)
    {
        aiMesh* mesh = InScene->mMeshes[InNode->mMeshes[i]];
        _Meshes.emplace_back(ProcessMesh(mesh, InScene));
    }

    for (unsigned int i = 0; i < InNode->mNumChildren; i++)
    {
        ProcessNode(InNode->mChildren[i], InScene);
    }
}

Mesh* Model::ProcessMesh(aiMesh* InMesh, const aiScene* InScene)
{
    std::vector<float>    vertices;
    std::vector<uint32_t> indices;
    Ref<Image>            diffuseTexture;
    Ref<Image>            normalTexture;
    Ref<Image>            roughnessMetallicTexture;

    for (unsigned int i = 0; i < InMesh->mNumVertices; i++)
    {
        if (_Flags & LOAD_VERTEX_POSITIONS)
        {
            vertices.push_back(InMesh->mVertices[i].x);
            vertices.push_back(InMesh->mVertices[i].y);
            vertices.push_back(InMesh->mVertices[i].z);
        }

        bool dontCalcTangent = false;
        if (_Flags & LOAD_UV)
        {
            if (InMesh->mTextureCoords[0])
            {
                vertices.push_back(InMesh->mTextureCoords[0][i].x);
                vertices.push_back(InMesh->mTextureCoords[0][i].y);
            }
            else
            {
                vertices.push_back(0);
                vertices.push_back(0);
                dontCalcTangent = true;
            }
        }

        if (_Flags & LOAD_NORMALS)
        {
            vertices.push_back(InMesh->mNormals[i].x);
            vertices.push_back(InMesh->mNormals[i].y);
            vertices.push_back(InMesh->mNormals[i].z);
        }

        if (_Flags & LOAD_TANGENT)
        {
            if (dontCalcTangent)
            {
                vertices.push_back(0);
                vertices.push_back(0);
                vertices.push_back(0);
            }
            else
            {
                vertices.push_back(InMesh->mTangents[i].x);
                vertices.push_back(InMesh->mTangents[i].y);
                vertices.push_back(InMesh->mTangents[i].z);
            }
        }

        if (_Flags & LOAD_BITANGENT)
        {
            if (dontCalcTangent)
            {
                vertices.push_back(0);
                vertices.push_back(0);
                vertices.push_back(0);
            }
            else
            {
                vertices.push_back(InMesh->mBitangents[i].x);
                vertices.push_back(InMesh->mBitangents[i].y);
                vertices.push_back(InMesh->mBitangents[i].z);
            }
        }
    }

    // The BLAS build, the path tracer's hit shaders and DrawIndexed all step through the VBO by this stride, so the
    // attributes written above must add up to exactly that. Catches VertexLayoutFor drifting from this loop.
    ENSURE(vertices.size() == size_t(InMesh->mNumVertices) * _VertexLayout.StrideFloats, "Vertex data doesn't match the model's vertex layout.");

    for (unsigned int i = 0; i < InMesh->mNumFaces; i++)
    {
        aiFace face = InMesh->mFaces[i];
        for (unsigned int j = 0; j < face.mNumIndices; j++)
            indices.push_back((uint32_t)face.mIndices[j]);
    }

    MaterialParams materialParams;
    if (InMesh->mMaterialIndex < InScene->mNumMaterials)
    {
        aiMaterial* material = InScene->mMaterials[InMesh->mMaterialIndex];
        materialParams       = ReadMaterialParams(material);
        diffuseTexture       = LoadMaterialTextures(material, aiTextureType_DIFFUSE, _AlbedoCache);
        normalTexture        = LoadMaterialTextures(material, aiTextureType_NORMALS, _NormalsCache);

        // glTF's combined metallic-roughness texture. Recent Assimp versions also report it as METALNESS; fall back
        // to its dedicated glTF slot for versions that don't.
        const aiTextureType metallicRoughnessType =
            material->GetTextureCount(aiTextureType_METALNESS) > 0 ? aiTextureType_METALNESS : aiTextureType_GLTF_METALLIC_ROUGHNESS;
        roughnessMetallicTexture = LoadMaterialTextures(material, metallicRoughnessType, _RoughnessMetallicCache);
    }

    return new Mesh(vertices, InMesh->mNumVertices, indices, diffuseTexture, normalTexture, roughnessMetallicTexture, materialParams);
}

Ref<Image> Model::LoadMaterialTextures(aiMaterial* InMat, aiTextureType InType, std::vector<Ref<Image>>& InCache)
{
    Ref<Image> textureOut;

    aiString str;
    InMat->GetTexture(InType, 0, &str);

    std::string textureName(str.C_Str());

    bool skip = false;
    for (unsigned int j = 0; j < InCache.size(); j++)
    {
        if (std::strcmp(InCache[j]->GetPath().c_str(), (_Directory + "\\" + textureName).c_str()) == 0)
        {
            textureOut = InCache[j];
            skip       = true;
            break;
        }
    }

    if (!skip)
    {
        if (!textureName.empty())
        {
            Ref<Image> texture =
                make_s<Image>(std::vector{ (_Directory + "\\" + textureName) }, InType == aiTextureType_NORMALS ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB);
            textureOut = texture;
            InCache.push_back(texture);
        }
    }

    if (!textureOut)
    {
        if (InType == aiTextureType_DIFFUSE)
        {
            textureOut = _DefaultAlbedo;
        }
        else if (InType == aiTextureType_NORMALS || InType == aiTextureType_HEIGHT)
        {
            textureOut = _DefaultNormal;
        }
        else
        {
            textureOut = _DefaultRoughnessMetallic;
        }
    }

    return textureOut;
}

void Model::DrawIndexed(const VkCommandBuffer& InCmd, const VkPipelineLayout& InLayout, const VkDescriptorSet& descSet)
{
    VkDeviceSize vertexOffset = 0;
    VkDeviceSize indexOffset  = 0;

    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, InLayout, 0, 1, &descSet, 0, nullptr);
    for (Mesh* mesh : _Meshes)
    {
        vkCmdBindVertexBuffers(InCmd, 0, 1, &_VBO->GetVKBuffer(), &vertexOffset);
        vkCmdBindIndexBuffer(InCmd, _IBO->GetVKBuffer(), indexOffset, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(InCmd, mesh->GetIndexCount(), 1, 0, 0, 0);

        vertexOffset += mesh->GetFloatCount() * sizeof(float);
        indexOffset += mesh->GetIndexCount() * sizeof(uint32_t);
    }
}

void Model::DrawGeometry(const VkCommandBuffer& InCmd, const std::function<void(const Mesh&)>& InBeforeEachMesh)
{
    VkDeviceSize vertexOffset = 0;
    VkDeviceSize indexOffset  = 0;

    for (Mesh* mesh : _Meshes)
    {
        if (InBeforeEachMesh)
        {
            InBeforeEachMesh(*mesh);
        }
        vkCmdBindVertexBuffers(InCmd, 0, 1, &_VBO->GetVKBuffer(), &vertexOffset);
        vkCmdBindIndexBuffer(InCmd, _IBO->GetVKBuffer(), indexOffset, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(InCmd, mesh->GetIndexCount(), 1, 0, 0, 0);

        vertexOffset += mesh->GetFloatCount() * sizeof(float);
        indexOffset += mesh->GetIndexCount() * sizeof(uint32_t);
    }
}

void Model::Draw(const VkCommandBuffer& InCmd, const VkPipelineLayout& InLayout, const VkDescriptorSet& descSet)
{
    VkDeviceSize vertexOffset = 0;
    vkCmdBindDescriptorSets(InCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, InLayout, 0, 1, &descSet, 0, nullptr);
    vkCmdBindVertexBuffers(InCmd, 0, 1, &_VBO->GetVKBuffer(), &vertexOffset);
    vkCmdDraw(InCmd, 36, 1, 0, 0);
}

const std::vector<Mesh*>& Model::GetMeshes() const
{
    return _Meshes;
}

int Model::GetMeshCount() const
{
    return _Meshes.size();
}

const Unique<VertexBuffer>& Model::GetVBO() const
{
    return _VBO;
}

const Unique<IndexBuffer>& Model::GetIBO() const
{
    return _IBO;
}

const VertexLayout& Model::GetVertexLayout() const
{
    return _VertexLayout;
}

uint32_t Model::GetVertexStride() const
{
    return _VertexLayout.StrideFloats * static_cast<uint32_t>(sizeof(float));
}