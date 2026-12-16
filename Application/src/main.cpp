#include "Engine/Engine.h"
#include "Engine/LightObject.h"
#include "Engine/Model.h"
#include "Engine/ParticleSystem.h"
#include "Engine/RendererType.h"
#include "Engine/Scene.h"
#include "Engine/SceneObject.h"
#include "Engine/StaticMeshObject.h"

#include <imgui.h>
#include <random>

namespace
{
// A torch's light and sparks sit this far above it, and its flame a little higher.
const glm::vec3 kTorchLightOffset(0.0f, 0.22f, 0.0f);
const glm::vec3 kTorchFlameOffset(0.0f, 0.28f, 0.0f);

// ── Raster scene: what changes each frame ───────────────
// The renderer only draws what the scene holds. Everything that moves or flickers by itself is done here, every frame
// (Engine::SetUpdateCallback), along with a window for moving things around.
class RasterSceneAnimation
{
   public:
    struct Torch
    {
        Ref<TorchFireGroup> Parts;
        float               MinIntensity; // the light flickers between these
        float               MaxIntensity;
    };

    Ref<LightObject>                   Sun;
    Ref<StaticMeshObject>              Helmet;
    std::vector<Ref<StaticMeshObject>> Emissives;
    std::vector<Torch>                 Torches;
    Ref<LightObject>                   RedLight;
    Ref<StaticMeshObject>              RedLightCube; // shows where the red light is

    void Update(float InDeltaTime)
    {
        DrawWindow();
        FlickerTorches(InDeltaTime);
        AnimateFlames(InDeltaTime);
        Helmet->Rotate(kHelmetSpinDegreesPerSecond * InDeltaTime, glm::vec3(0.0f, 1.0f, 0.0f));
        RedLightCube->SetPosition(RedLight->GetPosition());
    }

    static void PlaceTorch(TorchFireGroup& InTorch, const glm::vec3& InPosition)
    {
        InTorch.Torch->SetPosition(InPosition);
        InTorch.Light->SetPosition(InPosition + kTorchLightOffset);
        InTorch.Sparks->SetEmitterPosition(InPosition + kTorchLightOffset);
        InTorch.Flame->SetEmitterPosition(InPosition + kTorchFlameOffset);
    }

   private:
    static constexpr float kHelmetSpinDegreesPerSecond = 2.0f;
    static constexpr float kFlickerInterval            = 0.1f; // seconds between new torch intensities

    // The flame is a sprite sheet of 12 x 6 frames, played once a second.
    static constexpr int   kFlameColumns   = 12;
    static constexpr int   kFlameRows      = 6;
    static constexpr int   kFlameFrames    = kFlameColumns * kFlameRows;
    static constexpr float kFlameFrameTime = 1.0f / kFlameFrames;

    void FlickerTorches(float InDeltaTime)
    {
        _FlickerTimer -= InDeltaTime;
        if (_FlickerTimer > 0.0f)
        {
            return;
        }
        _FlickerTimer = kFlickerInterval;

        for (const Torch& torch : Torches)
        {
            torch.Parts->Light->SetIntensity(std::uniform_real_distribution<float>(torch.MinIntensity, torch.MaxIntensity)(_Random));
        }
    }

    void AnimateFlames(float InDeltaTime)
    {
        _FlameTimer += InDeltaTime;
        while (_FlameTimer >= kFlameFrameTime)
        {
            _FlameTimer -= kFlameFrameTime;
            _FlameFrame = (_FlameFrame + 1) % kFlameFrames;
        }

        // The offsets are the frame's far edges in texture coordinates (particle.frag subtracts one cell from them).
        const float rowOffset    = static_cast<float>(_FlameFrame % kFlameColumns + 1) / kFlameColumns;
        const float columnOffset = static_cast<float>(_FlameFrame / kFlameColumns + 1) / kFlameRows;
        for (const Torch& torch : Torches)
        {
            torch.Parts->Flame->RowOffset    = rowOffset;
            torch.Parts->Flame->ColumnOffset = columnOffset;
        }
    }

    void DrawWindow()
    {
        // Below the renderer's window the first time (ImGui remembers it in imgui.ini after that).
        ImGui::SetNextWindowPos(ImVec2(60.0f, 400.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(530.0f, 0.0f), ImGuiCond_FirstUseEver);
        ImGui::Begin("Scene");

        glm::vec3 sunPosition = Sun->GetPosition();
        if (ImGui::DragFloat3("Directional Light", &sunPosition.x, 0.1f, -50, 50))
        {
            Sun->SetPosition(sunPosition);
        }

        glm::vec3 helmetPosition = Helmet->GetPosition();
        if (ImGui::DragFloat3("Helmet", &helmetPosition.x, 0.01f, -10, 10))
        {
            Helmet->SetPosition(helmetPosition);
        }

        for (const Ref<StaticMeshObject>& emissive : Emissives)
        {
            glm::vec3 position = emissive->GetPosition();
            if (ImGui::DragFloat3(emissive->GetName().c_str(), &position.x, 0.01f, -10, 10))
            {
                emissive->SetPosition(position);
            }
        }

        for (const Torch& torch : Torches)
        {
            glm::vec3 position = torch.Parts->Torch->GetPosition();
            if (ImGui::DragFloat3(torch.Parts->Torch->GetName().c_str(), &position.x, 0.01f, -10, 10))
            {
                PlaceTorch(*torch.Parts, position);
            }
        }

        glm::vec3 redLightPosition = RedLight->GetPosition();
        if (ImGui::DragFloat3("Red Light", &redLightPosition.x, 0.01f, -10, 10))
        {
            RedLight->SetPosition(redLightPosition);
        }

        ImGui::End();
    }

    std::mt19937 _Random{ std::random_device{}() };
    float        _FlickerTimer = 0.0f;
    float        _FlameTimer   = 0.0f;
    int          _FlameFrame   = 0;
};
} // namespace

static Ref<Scene> CreateScene()
{
    auto& engine = Engine::Get();
    auto  scene  = make_s<Scene>();
    scene->SetCamera(engine.GetCamera());

    auto animation = make_s<RasterSceneAnimation>();

    // ── Sponza ──────────────────────────────────────────────
    auto sponzaModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/Sponza/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);
    auto sponza = make_s<StaticMeshObject>("Sponza", sponzaModel);

    sponza->SetScale(glm::vec3(0.005f));
    sponza->SetMaterial(engine.GetPBRMaterial());
    sponza->SetCastsShadow(true);
    scene->AddMeshObject(sponza);

    // ── Helmet ──────────────────────────────────────────────
    auto helmetModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/MaleniaHelmet/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);
    auto helmet = make_s<StaticMeshObject>("Helmet", helmetModel);

    helmet->SetPosition(glm::vec3(0.0f, 2.0f, 0.0f));
    helmet->Rotate(90, glm::vec3(0, 1, 0));
    helmet->SetScale(glm::vec3(0.7f));
    helmet->SetMaterial(engine.GetPBRMaterial());
    helmet->SetCastsShadow(true);
    scene->AddMeshObject(helmet);
    animation->Helmet = helmet;

    // ── Torches ─────────────────────────────────────────────
    auto torchModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/torch/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);

    auto particleTexture = engine.LoadTexture(std::string(SOLUTION_DIR) + "Engine/assets/textures/spark.png");
    auto fireTexture     = engine.LoadTexture(std::string(SOLUTION_DIR) + "Engine/assets/textures/fire_sprite_sheet.png");
    auto dustTexture     = engine.LoadTexture(std::string(SOLUTION_DIR) + "Engine/assets/textures/dust.png");

    struct TorchPlacement
    {
        glm::vec3 Position;
        float     RotationDeg;
        float     MinIntensity; // the light flickers between these
        float     MaxIntensity;
    };

    std::vector<TorchPlacement> torchPlacements = {
        { { 2.450f, 1.3f, 0.810f }, 90.0f, 12.5f, 25.0f },
        { { 0.610f, 1.3f, -1.170f }, -90.0f, 37.5f, 50.0f },
        { { 0.610f, 1.3f, 0.810f }, 90.0f, 6.25f, 12.5f },
        { { 2.450f, 1.3f, -1.170f }, -90.0f, 12.5f, 25.0f },
    };

    for (int i = 0; i < torchPlacements.size(); i++)
    {
        auto& placement = torchPlacements[i];

        auto torchObj   = make_s<StaticMeshObject>("Torch " + std::to_string(i + 1), torchModel);
        torchObj->SetPosition(placement.Position);
        torchObj->Rotate(placement.RotationDeg, glm::vec3(0, 1, 0));
        torchObj->SetScale(glm::vec3(0.3f));
        torchObj->SetMaterial(engine.GetPBRMaterial());
        torchObj->SetCastsShadow(false);
        scene->AddMeshObject(torchObj);

        auto light = make_s<LightObject>("Torch Light " + std::to_string(i + 1), LightType::Point);
        light->SetPosition(placement.Position + kTorchLightOffset);
        light->SetColor(glm::vec3(0.97f, 0.76f, 0.46f));
        light->SetIntensity(25.0f);
        light->SetCastsShadow(true);
        scene->AddPointLight(light);

        ParticleSpecs sparkSpecs{};
        sparkSpecs.ParticleCount       = 10;
        sparkSpecs.EnableNoise         = true;
        sparkSpecs.TrailLength         = 2;
        sparkSpecs.SphereRadius        = 0.05f;
        sparkSpecs.ImmortalParticle    = false;
        sparkSpecs.ParticleSize        = 0.5f;
        sparkSpecs.EmitterPos          = placement.Position + kTorchLightOffset;
        sparkSpecs.ParticleMinLifetime = 0.1f;
        sparkSpecs.ParticleMaxLifetime = 3.0f;
        sparkSpecs.MinVel              = glm::vec3(-1.0f, 0.1f, -1.0f);
        sparkSpecs.MaxVel              = glm::vec3(1.0f, 2.0f, 1.0f);

        auto sparks                    = engine.CreateParticleSystem(sparkSpecs, particleTexture);

        ParticleSpecs flameSpecs{};
        flameSpecs.ParticleCount       = 1;
        flameSpecs.ImmortalParticle    = true;
        flameSpecs.ParticleSize        = 13.0f;
        flameSpecs.EnableNoise         = false;
        flameSpecs.SphereRadius        = 0.0f;
        flameSpecs.TrailLength         = 0;
        flameSpecs.EmitterPos          = placement.Position + kTorchFlameOffset;
        flameSpecs.ParticleMinLifetime = 0.1f;
        flameSpecs.ParticleMaxLifetime = 1.5f;
        flameSpecs.MinVel              = glm::vec3(0.0f);
        flameSpecs.MaxVel              = glm::vec3(0.0f);

        auto flame                     = engine.CreateParticleSystem(flameSpecs, fireTexture);
        flame->RowOffset               = 0.0f;
        flame->RowCellSize             = 0.0833333333333333333333f;
        flame->ColumnCellSize          = 0.166666666666666f;
        flame->ColumnOffset            = 0.0f;

        scene->AddTorchGroup(torchObj, light, sparks, flame);
        animation->Torches.push_back({ scene->GetTorchGroups().back(), placement.MinIntensity, placement.MaxIntensity });
    }

    // ── Directional Light ───────────────────────────────────
    auto dirLight = make_s<LightObject>("Directional Light", LightType::Directional);
    dirLight->SetPosition(glm::vec3(-10.0f, 35.0f, -22.0f));
    dirLight->SetIntensity(10.0f);
    dirLight->SetColor(glm::vec3(1.0f));
    dirLight->SetCastsShadow(true);
    scene->SetDirectionalLight(dirLight);
    animation->Sun = dirLight;

    // ── Sword ───────────────────────────────────────────────
    auto swordModel = engine.LoadModel(std::string(SOLUTION_DIR) + "Engine/assets/models/sword/scene.gltf", LOAD_VERTEX_POSITIONS);
    auto sword      = make_s<StaticMeshObject>("Sword", swordModel);

    sword->SetPosition(glm::vec3(-2, 7, 0));
    sword->Rotate(54, glm::vec3(0, 0, 1));
    sword->Rotate(90, glm::vec3(0, 1, 0));
    sword->SetScale(glm::vec3(0.7f));
    sword->SetMaterial(engine.GetEmissiveMaterial());
    sword->SetEmission(glm::vec3(0.1f, 3.0f, 0.1f), 1.0f); // flat green, bright enough to bloom
    scene->AddEmissiveObject(sword);
    animation->Emissives.push_back(sword);

    // ── Skybox ──────────────────────────────────────────────
    const uint32_t vertexCount               = 3 * 6 * 6;
    const float    cubeVertices[vertexCount] = {
        -1.0f, 1.0f,  -1.0f, -1.0f, -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, 1.0f,  1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, -1.0f, 1.0f, -1.0f,
        -1.0f, -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, 1.0f,  1.0f,  -1.0f, -1.0f, 1.0f,  1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, 1.0f,  1.0f, 1.0f,
        1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  -1.0f, 1.0f,  -1.0f, -1.0f, -1.0f, -1.0f, 1.0f,  -1.0f, 1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  1.0f, 1.0f,
        1.0f,  -1.0f, 1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, 1.0f,  -1.0f, 1.0f,  1.0f,  -1.0f, 1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  1.0f,  -1.0f, 1.0f,  1.0f, -1.0f,
        1.0f,  -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, 1.0f,  1.0f,  -1.0f, -1.0f, 1.0f,  -1.0f, -1.0f, -1.0f, -1.0f, 1.0f,  1.0f,  -1.0f, 1.0f,
    };

    std::vector<std::string> skyboxFaces{
        std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/right.png", std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/left.png",
        std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/top.png",   std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/bottom.png",
        std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/front.png", std::string(SOLUTION_DIR) + "Engine/assets/textures/skybox/Night/back.png",
    };

    // TODO: handle skybox and debug models seperately as they're special.
    auto skyboxModel = engine.LoadModel(cubeVertices, vertexCount, skyboxFaces);
    auto skybox      = make_s<StaticMeshObject>("Skybox", skyboxModel);

    skybox->SetMaterial(engine.GetSkyboxMaterial());
    scene->SetSkybox(skybox);

    // ── Debug Cube ──────────────────────────────────────────
    auto cubeModel = engine.LoadModel(cubeVertices, vertexCount);
    auto debugCube = make_s<StaticMeshObject>("Light Cube", cubeModel);

    debugCube->SetPosition(glm::vec3(-0.3f, 3.190f, -0.180f));
    debugCube->SetScale(glm::vec3(0.05f));
    debugCube->SetMaterial(engine.GetCubeMaterial());
    debugCube->SetEmission(glm::vec3(4.5f, 1.0f, 1.0f), 1.0f);
    scene->AddDebugObject(debugCube);
    animation->RedLightCube = debugCube;

    // ── Red Point Light ─────────────────────────────────────
    auto redLight = make_s<LightObject>("Red Light", LightType::Point);
    redLight->SetPosition(glm::vec3(-0.3f, 3.190f, -0.180f));
    redLight->SetColor(glm::vec3(1.0f, 0.0f, 0.0f));
    redLight->SetIntensity(500.0f);
    redLight->SetCastsShadow(true);
    scene->AddPointLight(redLight);
    animation->RedLight = redLight;

    // ── Ambient Particles ───────────────────────────────────
    ParticleSpecs ambientSpecs{};
    ambientSpecs.ParticleCount       = 500;
    ambientSpecs.EnableNoise         = true;
    ambientSpecs.TrailLength         = 0;
    ambientSpecs.SphereRadius        = 5.0f;
    ambientSpecs.ImmortalParticle    = true;
    ambientSpecs.ParticleSize        = 0.5f;
    ambientSpecs.EmitterPos          = glm::vec3(0, 2.0f, 0);
    ambientSpecs.ParticleMinLifetime = 5.0f;
    ambientSpecs.ParticleMaxLifetime = 10.0f;
    ambientSpecs.MinVel              = glm::vec3(-0.3f, -0.3f, -0.3f);
    ambientSpecs.MaxVel              = glm::vec3(0.3f, 0.3f, 0.3f);

    scene->SetAmbientParticles(engine.CreateParticleSystem(ambientSpecs, dustTexture));

    engine.SetUpdateCallback([animation](float InDeltaTime) { animation->Update(InDeltaTime); });

    return scene;
}

// ── Path tracer scene ───────────────────────────────────────
// Geometry only: no raster materials, particles, skybox cube or debug meshes. In a path tracer,
// light comes from the sky, the sun (the directional light) and emissive surfaces: here the sword
// and a red sphere, which are real light sources that light up their surroundings.
// Every object can be moved, rotated, rescaled and spun from the path tracer's ImGui panel.
static Ref<Scene> CreatePathTracerScene()
{
    auto& engine = Engine::Get();
    auto  scene  = make_s<Scene>();
    scene->SetCamera(engine.GetCamera());

    auto sponzaModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/Sponza/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);

    auto sponza = make_s<StaticMeshObject>("Sponza", sponzaModel);
    sponza->SetScale(glm::vec3(0.005f));
    scene->AddMeshObject(sponza);

    auto helmetModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/MaleniaHelmet/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);

    auto helmet = make_s<StaticMeshObject>("Helmet", helmetModel);
    helmet->SetPosition(glm::vec3(0.0f, 2.0f, 0.0f));
    helmet->Rotate(90, glm::vec3(0, 1, 0));
    helmet->SetScale(glm::vec3(0.7f));
    scene->AddMeshObject(helmet);

    // ── Emissive objects: light sources made of geometry ──
    // Same sword as the raster scene, glowing green like it does there, but lower down so it lights the atrium.
    auto swordModel = engine.LoadModel(
        std::string(SOLUTION_DIR) + "Engine/assets/models/sword/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV);

    auto sword = make_s<StaticMeshObject>("Sword", swordModel);
    sword->SetPosition(glm::vec3(-2.0f, 2.2f, 0.0f));
    sword->Rotate(54, glm::vec3(0, 0, 1));
    sword->Rotate(90, glm::vec3(0, 1, 0));
    sword->SetScale(glm::vec3(0.7f));
    sword->SetEmission(glm::vec3(0.05f, 1.0f, 0.1f), 4.0f);
    scene->AddEmissiveObject(sword);

    auto sphereModel = engine.LoadModel(std::string(SOLUTION_DIR) + "Engine/assets/models/UnitSphere/unit_sphere.obj", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_UV);

    auto redSphere   = make_s<StaticMeshObject>("Red Sphere", sphereModel);
    redSphere->SetPosition(glm::vec3(2.0f, 0.5f, 0.0f));
    redSphere->SetScale(glm::vec3(0.25f));
    redSphere->SetEmission(glm::vec3(1.0f, 0.1f, 0.05f), 15.0f);
    scene->AddEmissiveObject(redSphere);

    auto sun = make_s<LightObject>("Sun", LightType::Directional);
    sun->SetPosition(glm::vec3(-10.0f, 35.0f, -22.0f));
    sun->SetIntensity(10.0f);
    sun->SetColor(glm::vec3(1.0f));
    scene->SetDirectionalLight(sun);

    return scene;
}

// Usage: App.exe [-pathtracer | -pt] [-rasterizer | -rs]   (default: rasterizer)
// In Visual Studio: Project Properties > Debugging > Command Arguments.
static RendererType ParseRendererType(int argc, char** argv)
{
    RendererType type = RendererType::Rasterizer;
    for (int i = 1; i < argc; i++)
    {
        const std::string arg = argv[i];
        if (arg == "-pathtracer" || arg == "-pt")
        {
            type = RendererType::PathTracer;
        }
        else if (arg == "-rasterizer" || arg == "-rs")
        {
            type = RendererType::Rasterizer;
        }
    }
    return type;
}

int main(int argc, char** argv)
{
    const RendererType rendererType = ParseRendererType(argc, argv);

    Engine::Get().Init(rendererType);
    Engine::Get().SetScene(rendererType == RendererType::PathTracer ? CreatePathTracerScene() : CreateScene());
    Engine::Get().Run();

    return 0;
}
