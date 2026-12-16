#include "Engine.h"
#include "EngineInternal.h"
#include "Image.h"
#include "Model.h"
#include "ParticleSystem.h"
#include "Renderer/ForwardRenderer.h"
#include "Scene.h"

// Create with new because EngineInternal constructor is private and can only be accessed from this class
Engine::Engine() : _Internal(Unique<EngineInternal>(new EngineInternal()))
{
}

Engine& Engine::Get()
{
    // This uses the constructor above which initializes _Internal.
    static Engine instance;
    return instance;
}

void Engine::Init(RendererType InRendererType)
{
    _Internal->Init(InRendererType);
}

void Engine::Run()
{
    _Internal->Run();
}

Ref<Camera> Engine::GetCamera()
{
    return _Internal->_Camera;
}

void Engine::SetScene(const Ref<Scene>& InScene)
{
    _Internal->_Renderer->SetScene(InScene);
}

void Engine::SetUpdateCallback(UpdateCallback InCallback)
{
    _Internal->_UpdateCallback = std::move(InCallback);
}

Ref<Model> Engine::LoadModel(const float* InVertices, uint32_t InVertexCount, const std::vector<std::string>& InFaces)
{
    return make_s<Model>(InVertices, InVertexCount, make_s<Image>(InFaces, VK_FORMAT_R8G8B8A8_SRGB));
}

Ref<Model> Engine::LoadModel(const float* InVertices, uint32_t InVertexCount)
{
    return make_s<Model>(InVertices, InVertexCount);
}

Ref<Model> Engine::LoadModel(const std::string& InPath, LoadingFlags InFlags)
{
    return make_s<Model>(InPath, InFlags);
}

// Plain images - meaningful to both renderers.
Ref<Image> Engine::LoadTexture(const std::string& InPath)
{
    return make_s<Image>(std::vector{ InPath }, VK_FORMAT_R8G8B8A8_SRGB);
}

Ref<Image> Engine::LoadCubemap(const std::vector<std::string>& InFaces)
{
    return make_s<Image>(InFaces, VK_FORMAT_R8G8B8A8_SRGB);
}

// Raster materials are pipelines + descriptor layouts; they have no meaning to the path tracer. TryGetRasterizer is
// null for any other renderer.
Ref<Material> Engine::GetPBRMaterial()
{
    auto* rasterizer = _Internal->TryGetRasterizer();
    if (NOT ENSURE_CHECK(rasterizer, "Rendering mode needs to be Rasterizer for this."))
    {
        return nullptr;
    }
    return rasterizer->GetPBRMaterial();
}

Ref<Material> Engine::GetEmissiveMaterial()
{
    auto* rasterizer = _Internal->TryGetRasterizer();
    if (NOT ENSURE_CHECK(rasterizer, "Rendering mode needs to be Rasterizer for this."))
    {
        return nullptr;
    }
    return rasterizer->GetEmissiveMaterial();
}

Ref<Material> Engine::GetSkyboxMaterial()
{
    auto* rasterizer = _Internal->TryGetRasterizer();
    if (NOT ENSURE_CHECK(rasterizer, "Rendering mode needs to be Rasterizer for this."))
    {
        return nullptr;
    }
    return rasterizer->GetSkyboxMaterial();
}

Ref<Material> Engine::GetCubeMaterial()
{
    auto* rasterizer = _Internal->TryGetRasterizer();
    if (NOT ENSURE_CHECK(rasterizer, "Rendering mode needs to be Rasterizer for this."))
    {
        return nullptr;
    }
    return rasterizer->GetCubeMaterial();
}

Ref<ParticleSystem> Engine::CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture)
{
    auto* rasterizer = _Internal->TryGetRasterizer();
    if (NOT ENSURE_CHECK(rasterizer, "Rendering mode needs to be Rasterizer for this."))
    {
        return nullptr;
    }
    return rasterizer->CreateParticleSystem(InSpecs, InTexture);
}
