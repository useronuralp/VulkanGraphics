#pragma once
#include "core.h"
#include <functional>

class SceneObject
{
   public:
    SceneObject() = default;
    SceneObject(const std::string& InName);
    virtual ~SceneObject() = default;

    void SetPosition(const glm::vec3& InPosition);
    void SetRotation(const glm::vec3& InEulerDegrees);
    void SetScale(const glm::vec3& InScale);
    void SetCastsShadow(bool InCasts);

    void Translate(const glm::vec3& InDelta);
    void Rotate(float InAngleDeg, const glm::vec3& InAxis);

    // What this object does by itself each frame (animation, gameplay, its ImGui controls). Scene::Update calls it with
    // the frame's delta time in seconds, before the renderer reads the scene.
    // The object owns its callback, so capture the object itself as a raw pointer (Ref::get()), never as a Ref: that
    // Ref would keep the object alive forever, and with it its model's GPU buffers.
    void SetUpdateCallback(std::function<void(float)> InCallback);
    void Update(float InDeltaTime);

    const glm::vec3& GetPosition() const;
    const glm::vec3& GetRotation() const;
    const glm::vec3& GetScale() const;
    const glm::mat4& GetTransform();
    bool             GetCastsShadow() const;

    void               SetName(const std::string& InName);
    const std::string& GetName() const;

   protected:
    void MarkDirty();
    bool _CastsShadow = false;

   private:
    void RecalculateTransform();

    glm::vec3 _Position  = glm::vec3(0.0f);
    glm::vec3 _Rotation  = glm::vec3(0.0f); // euler degrees
    glm::vec3 _Scale     = glm::vec3(1.0f);
    glm::mat4 _Transform = glm::mat4(1.0f);
    bool      _Dirty     = true;

    std::function<void(float)> _UpdateCallback = nullptr;

    std::string _Name    = "Unnamed";
};