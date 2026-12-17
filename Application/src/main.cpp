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

// TODO: need to move these vars out of here.
namespace
{
const glm::vec3 kTorchLightOffset(0.0f, 0.22f, 0.0f);
const glm::vec3 kTorchFlameOffset(0.0f, 0.28f, 0.0f);

constexpr float kHelmetSpinDegreesPerSecond = 2.0f;
constexpr float kFlickerInterval            = 0.1f;

constexpr int   kFlameColumns               = 12;
constexpr int   kFlameRows                  = 6;
constexpr int   kFlameFrames                = kFlameColumns * kFlameRows;
constexpr float kFlameFrameTime             = 1.0f / kFlameFrames;

bool DragPositionInSceneWindow(const std::string& InLabel, glm::vec3& InOutPosition, float InSpeed, float InRange)
{
    // TODO: IMGUI calls here are a big red flag need a central location for the UI code, for now this helper creates a debug window for the movable objects in the scene.
    ImGui::SetNextWindowPos(ImVec2(60.0f, 400.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(530.0f, 0.0f), ImGuiCond_FirstUseEver);
    const bool visible = ImGui::Begin("Scene"); // false while collapsed
    const bool dragged = visible && ImGui::DragFloat3(InLabel.c_str(), &InOutPosition.x, InSpeed, -InRange, InRange);
    ImGui::End();
    return dragged;
}
} // namespace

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

static Ref<Scene> CreateRasterScene()
{
    // Everything that moves, flickers or has a row in the "Scene" window does it from its own update callback, which
    // Scene::Update runs every frame. A callback captures its own object as a raw pointer (self), never as a Ref.
    auto&      engine = Engine::Get();
    Ref<Scene> scene  = make_s<Scene>();
    scene->SetCamera(engine.GetCamera());

    // ── Sponza ──────────────────────────────────────────────
    auto sponza = make_s<StaticMeshObject>(
        "Sponza",
        engine.LoadModel(
            std::string(SOLUTION_DIR) + "Engine/assets/models/Sponza/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV));

    sponza->SetScale(glm::vec3(0.005f));
    sponza->SetMaterial(engine.GetPBRMaterial());
    sponza->SetCastsShadow(true);
    scene->AddMeshObject(sponza);

    // ── Helmet ──────────────────────────────────────────────
    auto helmet = make_s<StaticMeshObject>(
        "Helmet",
        engine.LoadModel(
            std::string(SOLUTION_DIR) + "Engine/assets/models/MaleniaHelmet/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV));

    helmet->SetPosition(glm::vec3(0.0f, 2.0f, 0.0f));
    helmet->Rotate(90, glm::vec3(0, 1, 0));
    helmet->SetScale(glm::vec3(0.7f));
    helmet->SetMaterial(engine.GetPBRMaterial());
    helmet->SetCastsShadow(true);
    helmet->SetUpdateCallback(
        [self = helmet.get()](float InDeltaTime)
        {
            glm::vec3 position = self->GetPosition();
            if (DragPositionInSceneWindow(self->GetName(), position, 0.01f, 10.0f))
            {
                self->SetPosition(position);
            }
            self->Rotate(kHelmetSpinDegreesPerSecond * InDeltaTime, glm::vec3(0.0f, 1.0f, 0.0f));
        });
    scene->AddMeshObject(helmet);

    // ── Torches ─────────────────────────────────────────────
    // One model for all four torches.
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
        // Flickers: a new random brightness in the torch's range every kFlickerInterval seconds.
        std::uniform_real_distribution<float> brightness(placement.MinIntensity, placement.MaxIntensity);
        light->SetUpdateCallback(
            [self = light.get(), brightness, random = std::mt19937{ std::random_device{}() }, timer = 0.0f](float InDeltaTime) mutable
            {
                timer -= InDeltaTime;
                if (timer > 0.0f)
                {
                    return;
                }
                timer = kFlickerInterval;
                self->SetIntensity(brightness(random));
            });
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

        // Dragging the torch carries its light, sparks and flame along. It also plays its flame's sprite sheet.
        torchObj->SetUpdateCallback(
            [self = torchObj.get(), light, sparks, flame, flameTimer = 0.0f, flameFrame = 0](float InDeltaTime) mutable
            {
                glm::vec3 position = self->GetPosition();
                if (DragPositionInSceneWindow(self->GetName(), position, 0.01f, 10.0f))
                {
                    self->SetPosition(position);
                    light->SetPosition(position + kTorchLightOffset);
                    sparks->SetEmitterPosition(position + kTorchLightOffset);
                    flame->SetEmitterPosition(position + kTorchFlameOffset);
                }

                flameTimer += InDeltaTime;
                while (flameTimer >= kFlameFrameTime)
                {
                    flameTimer -= kFlameFrameTime;
                    flameFrame = (flameFrame + 1) % kFlameFrames;
                }

                // The offsets are the frame's far edges in texture coordinates (particle.frag subtracts one cell from them).
                flame->RowOffset    = static_cast<float>(flameFrame % kFlameColumns + 1) / kFlameColumns;
                flame->ColumnOffset = static_cast<float>(flameFrame / kFlameColumns + 1) / kFlameRows;
            });

        scene->AddTorchGroup(torchObj, light, sparks, flame);
    }

    // ── Directional Light ───────────────────────────────────
    auto dirLight = make_s<LightObject>("Directional Light", LightType::Directional);
    dirLight->SetPosition(glm::vec3(-10.0f, 35.0f, -22.0f));
    dirLight->SetIntensity(10.0f);
    dirLight->SetColor(glm::vec3(1.0f));
    dirLight->SetCastsShadow(true);
    dirLight->SetUpdateCallback(
        [self = dirLight.get()](float)
        {
            glm::vec3 position = self->GetPosition();
            if (DragPositionInSceneWindow(self->GetName(), position, 0.1f, 50.0f))
            {
                self->SetPosition(position);
            }
        });
    scene->SetDirectionalLight(dirLight);

    // ── Sword ───────────────────────────────────────────────
    auto sword = make_s<StaticMeshObject>("Sword", engine.LoadModel(std::string(SOLUTION_DIR) + "Engine/assets/models/sword/scene.gltf", LOAD_VERTEX_POSITIONS));

    sword->SetPosition(glm::vec3(-2, 7, 0));
    sword->Rotate(54, glm::vec3(0, 0, 1));
    sword->Rotate(90, glm::vec3(0, 1, 0));
    sword->SetScale(glm::vec3(0.7f));
    sword->SetMaterial(engine.GetEmissiveMaterial());
    sword->SetEmission(glm::vec3(0.1f, 3.0f, 0.1f), 1.0f); // flat green, bright enough to bloom
    sword->SetUpdateCallback(
        [self = sword.get()](float)
        {
            glm::vec3 position = self->GetPosition();
            if (DragPositionInSceneWindow(self->GetName(), position, 0.01f, 10.0f))
            {
                self->SetPosition(position);
            }
        });
    scene->AddEmissiveObject(sword);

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

    auto skybox = make_s<StaticMeshObject>("Skybox", engine.LoadModel(cubeVertices, vertexCount, skyboxFaces));
    skybox->SetMaterial(engine.GetSkyboxMaterial());
    scene->SetSkybox(skybox);

    // ── Red Point Light ─────────────────────────────────────
    auto redLight = make_s<LightObject>("Red Light", LightType::Point);
    redLight->SetPosition(glm::vec3(-0.3f, 3.190f, -0.180f));
    redLight->SetColor(glm::vec3(1.0f, 0.0f, 0.0f));
    redLight->SetIntensity(500.0f);
    redLight->SetCastsShadow(true);
    redLight->SetUpdateCallback(
        [self = redLight.get()](float)
        {
            glm::vec3 position = self->GetPosition();
            if (DragPositionInSceneWindow(self->GetName(), position, 0.01f, 10.0f))
            {
                self->SetPosition(position);
            }
        });
    scene->AddPointLight(redLight);

    // ── Debug Cube ──────────────────────────────────────────
    // Shows where the red light is. Debug objects update after the lights, so it follows the light the same frame.
    auto debugCube = make_s<StaticMeshObject>("Light Cube", engine.LoadModel(cubeVertices, vertexCount));

    debugCube->SetPosition(redLight->GetPosition());
    debugCube->SetScale(glm::vec3(0.05f));
    debugCube->SetMaterial(engine.GetCubeMaterial());
    debugCube->SetEmission(glm::vec3(4.5f, 1.0f, 1.0f), 1.0f);
    debugCube->SetUpdateCallback([self = debugCube.get(), redLight](float) { self->SetPosition(redLight->GetPosition()); });
    scene->AddDebugObject(debugCube);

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

    return scene;
}

static Ref<Scene> CreatePathTracerScene()
{
    auto&      engine = Engine::Get();
    Ref<Scene> scene  = make_s<Scene>();
    scene->SetCamera(engine.GetCamera());

    auto sponza = make_s<StaticMeshObject>(
        "Sponza",
        engine.LoadModel(
            std::string(SOLUTION_DIR) + "Engine/assets/models/Sponza/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV));
    sponza->SetScale(glm::vec3(0.005f));
    scene->AddMeshObject(sponza);

    auto helmet = make_s<StaticMeshObject>(
        "Helmet",
        engine.LoadModel(
            std::string(SOLUTION_DIR) + "Engine/assets/models/MaleniaHelmet/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV));
    helmet->SetPosition(glm::vec3(0.0f, 2.0f, 0.0f));
    helmet->Rotate(90, glm::vec3(0, 1, 0));
    helmet->SetScale(glm::vec3(0.7f));
    scene->AddMeshObject(helmet);

    // ── Emissive objects: light sources made of geometry ──
    // Same sword as the raster scene, glowing green like it does there, but lower down so it lights the atrium.
    auto sword = make_s<StaticMeshObject>(
        "Sword",
        engine.LoadModel(
            std::string(SOLUTION_DIR) + "Engine/assets/models/sword/scene.gltf", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_BITANGENT | LOAD_TANGENT | LOAD_UV));
    sword->SetPosition(glm::vec3(-2.0f, 2.2f, 0.0f));
    sword->Rotate(54, glm::vec3(0, 0, 1));
    sword->Rotate(90, glm::vec3(0, 1, 0));
    sword->SetScale(glm::vec3(0.7f));
    sword->SetEmission(glm::vec3(0.05f, 1.0f, 0.1f), 4.0f);
    scene->AddEmissiveObject(sword);

    auto redSphere = make_s<StaticMeshObject>(
        "Red Sphere", engine.LoadModel(std::string(SOLUTION_DIR) + "Engine/assets/models/UnitSphere/unit_sphere.obj", LOAD_VERTEX_POSITIONS | LOAD_NORMALS | LOAD_UV));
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

int main(int argc, char** argv)
{
    const RendererType rendererType = ParseRendererType(argc, argv);

    Engine::Get().Init(rendererType);
    Engine::Get().SetScene(rendererType == RendererType::PathTracer ? CreatePathTracerScene() : CreateRasterScene());
    Engine::Get().Run();

    return 0;
}
