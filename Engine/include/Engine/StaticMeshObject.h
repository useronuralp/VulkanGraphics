#pragma once
#include "SceneObject.h"

class Model;
class Material;

class StaticMeshObject : public SceneObject
{
   public:
    StaticMeshObject() = default;
    StaticMeshObject(const std::string& InName, Ref<Model> InModel);

    void          SetMaterial(Ref<Material> InMaterial);
    Ref<Material> GetMaterial() const;

    void       SetModel(Ref<Model> InModel);
    Ref<Model> GetModel() const;

    // Makes the whole object a light source in the path tracer: every surface emits Colour * Strength (radiance),
    // replacing whatever emission its materials have. Strength 0 (the default) = not a light. The rasterizer only
    // uses it for its unlit objects (emissive and debug objects): they're drawn in flat Colour * Strength, which lights
    // nothing around them.
    void      SetEmission(const glm::vec3& InColor, float InStrength);
    glm::vec3 GetEmissionColor() const;
    float     GetEmissionStrength() const;
    glm::vec3 GetEmission() const; // Colour * Strength

   private:
    Ref<Model>    _Model;
    Ref<Material> _Material;

    glm::vec3 _EmissionColor{ 1.0f };
    float     _EmissionStrength = 0.0f;
};
