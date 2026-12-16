#pragma once

#include "core.h"

#include <functional>

class EngineInternal;
class Scene;
class Camera;
class Model;
class Image;
class Material;
class ParticleSystem;
struct ParticleSpecs;
enum LoadingFlags;
enum class RendererType;

class Engine
{
   public:
    // public API
    void           Init(RendererType InRendererType);
    void           Run();
    static Engine& Get();

    Ref<Camera> GetCamera();
    void        SetScene(const Ref<Scene>& InScene);

    // Runs once per frame, before the renderer draws it, with the frame's delta time in seconds. The place for whatever
    // the app does to its scene each frame (animation, gameplay) and for its own ImGui windows.
    using UpdateCallback = std::function<void(float InDeltaTime)>;
    void SetUpdateCallback(UpdateCallback InCallback);

    // Model loading
    Ref<Model> LoadModel(const std::string& InPath, LoadingFlags InFlags);
    Ref<Model> LoadModel(const float* InVertices, uint32_t InVertexCount, const std::vector<std::string>& InFaces);
    Ref<Model> LoadModel(const float* InVertices, uint32_t InVertexCount);

    // Texture loading
    Ref<Image> LoadTexture(const std::string& InPath);
    Ref<Image> LoadCubemap(const std::vector<std::string>& InFaces);

    // Materials
    Ref<Material> GetPBRMaterial();
    Ref<Material> GetEmissiveMaterial();
    Ref<Material> GetSkyboxMaterial();
    Ref<Material> GetCubeMaterial();

    // Particles
    Ref<ParticleSystem> CreateParticleSystem(const ParticleSpecs& InSpecs, const Ref<Image>& InTexture);
    //  ~public API end

   private:
    Engine();
    ~Engine()                        = default;
    Engine(const Engine&)            = delete;
    Engine& operator=(const Engine&) = delete;

    Unique<EngineInternal> _Internal;
    friend class EngineInternal;
};