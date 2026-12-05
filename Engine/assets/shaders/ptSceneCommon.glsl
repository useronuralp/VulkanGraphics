// Shared by every ptScene* ray tracing stage.
// The payloads are the interface between stages, so every stage must see exactly the same definitions.

// What the closest-hit or miss shader reports back to raygen about the surface a ray hit. Raygen owns the
// variable (rayPayloadEXT); the shader that runs for the ray writes into it (rayPayloadInEXT), and raygen reads
// it after traceRayEXT returns. All the lighting maths happens in raygen: hit shaders only describe surfaces.
// Lives at payload location 0.
struct HitInfo
{
    vec3  geometricNormal; // true triangle normal in world space, flipped to face the incoming ray
    float hitT;            // distance along the ray to the hit; -1 = the ray hit nothing (miss shader)
    vec3  shadingNormal;   // interpolated vertex normal + normal map, same side as geometricNormal
    uint  geometryRecord;  // gl_InstanceCustomIndexEXT + gl_GeometryIndexEXT: one per mesh
    vec3  baseColor;       // linear RGB, texture * factor
    float metallic;        // 0 = dielectric, 1 = metal
    vec3  emission;        // emitted radiance (object override, else the material's)
    float roughness;       // perceptual roughness, glTF convention (GGX alpha = roughness^2)
    float lightPdfArea;    // if emissive: probability density (per unit area) that emitter sampling picks this
                           // point; raygen turns it into per-solid-angle for MIS. 0 = not reachable that way.
};

#define PAYLOAD_SURFACE 0 // location of the HitInfo payload
#define PAYLOAD_SHADOW  1 // location of the shadow-ray payload: a uint, 1 = reached the target unblocked

#define MISS_SURFACE 0 // miss record for surface rays: writes hitT = -1
#define MISS_SHADOW  1 // miss record for shadow rays:  writes 1 to the shadow payload
