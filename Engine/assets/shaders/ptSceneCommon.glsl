// Shared by ptScene.rgen / ptScene.rmiss / ptScene.rchit.
// The payload is the interface between those stages, so every stage must see exactly the same definition.

// What a hit or miss shader reports back to raygen. Raygen owns the variable (rayPayloadEXT); the hit/miss
// shader that runs for the ray writes into it (rayPayloadInEXT), and raygen reads it after traceRayEXT returns.
struct HitInfo
{
    vec3  normal;         // geometric normal in world space, flipped to face the incoming ray
    float hitT;           // distance along the ray to the hit; -1 = the ray hit nothing
    uint  geometryRecord; // gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT: one per mesh
    uint  instanceIndex;  // gl_InstanceID: one per scene object
};
