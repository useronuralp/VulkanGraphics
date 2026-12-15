#include "Engine/Engine.h"
#include "Engine/LightObject.h"
#include "Engine/Model.h"
#include "Engine/ParticleSystem.h"
#include "Engine/RendererType.h"
#include "Engine/Scene.h"
#include "Engine/SceneObject.h"
#include "Engine/StaticMeshObject.h"

static Ref<Scene> CreateScene()
{
    auto& engine = Engine::Get();
    auto  scene  = make_s<Scene>();
    scene->SetCamera(engine.GetCamera());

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
    };

    std::vector<TorchPlacement> torchPlacements = {
        { { 2.450f, 1.3f, 0.810f }, 90.0f },
        { { 0.610f, 1.3f, -1.170f }, -90.0f },
        { { 0.610f, 1.3f, 0.810f }, 90.0f },
        { { 2.450f, 1.3f, -1.170f }, -90.0f },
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
        light->SetPosition(placement.Position + glm::vec3(0.0f, 0.22f, 0.0f));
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
        sparkSpecs.EmitterPos          = placement.Position + glm::vec3(0.0f, 0.22f, 0.0f);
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
        flameSpecs.EmitterPos          = placement.Position + glm::vec3(0.0f, 0.28f, 0.0f);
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
    }

    // ── Directional Light ───────────────────────────────────
    auto dirLight = make_s<LightObject>("Directional Light", LightType::Directional);
    dirLight->SetPosition(glm::vec3(-10.0f, 35.0f, -22.0f));
    dirLight->SetIntensity(10.0f);
    dirLight->SetColor(glm::vec3(1.0f));
    dirLight->SetCastsShadow(true);
    scene->SetDirectionalLight(dirLight);

    // ── Sword ───────────────────────────────────────────────
    auto swordModel = engine.LoadModel(std::string(SOLUTION_DIR) + "Engine/assets/models/sword/scene.gltf", LOAD_VERTEX_POSITIONS);
    auto sword      = make_s<StaticMeshObject>("Sword", swordModel);

    sword->SetPosition(glm::vec3(-2, 7, 0));
    sword->Rotate(54, glm::vec3(0, 0, 1));
    sword->Rotate(90, glm::vec3(0, 1, 0));
    sword->SetScale(glm::vec3(0.7f));
    sword->SetMaterial(engine.GetEmissiveMaterial());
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
    scene->AddDebugObject(debugCube);

    // ── Red Point Light ─────────────────────────────────────
    auto redLight = make_s<LightObject>("Red Light", LightType::Point);
    redLight->SetPosition(glm::vec3(-0.3f, 3.190f, -0.180f));
    redLight->SetColor(glm::vec3(1.0f, 0.0f, 0.0f));
    redLight->SetIntensity(500.0f);
    redLight->SetCastsShadow(true);
    scene->AddPointLight(redLight);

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

// Usage: App.exe [--pathtracer | -pt] [--rasterizer | -rs]   (default: rasterizer)
// In Visual Studio: Project Properties > Debugging > Command Arguments.
static RendererType ParseRendererType(int argc, char** argv)
{
    RendererType type = RendererType::Rasterizer;
    for (int i = 1; i < argc; i++)
    {
        const std::string arg = argv[i];
        if (arg == "--pathtracer" || arg == "-pt")
        {
            type = RendererType::PathTracer;
        }
        else if (arg == "--rasterizer" || arg == "-rs")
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
