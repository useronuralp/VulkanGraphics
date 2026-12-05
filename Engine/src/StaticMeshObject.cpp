#include "Material.h"
#include "StaticMeshObject.h"
StaticMeshObject::StaticMeshObject(const std::string& InName, Ref<Model> InModel) : SceneObject(InName), _Model(InModel)
{
}

void StaticMeshObject::SetModel(Ref<Model> InModel)
{
    _Model = InModel;
}

Ref<Model> StaticMeshObject::GetModel() const
{
    return _Model;
}

void StaticMeshObject::SetMaterial(Ref<Material> InMaterial)
{
    _Material = InMaterial;
}

Ref<Material> StaticMeshObject::GetMaterial() const
{
    return _Material;
}

void StaticMeshObject::SetEmission(const glm::vec3& InColor, float InStrength)
{
    _EmissionColor    = InColor;
    _EmissionStrength = InStrength;
}

glm::vec3 StaticMeshObject::GetEmissionColor() const
{
    return _EmissionColor;
}

float StaticMeshObject::GetEmissionStrength() const
{
    return _EmissionStrength;
}

glm::vec3 StaticMeshObject::GetEmission() const
{
    return _EmissionColor * _EmissionStrength;
}