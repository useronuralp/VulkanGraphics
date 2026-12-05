#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require

#include "ptSceneCommon.glsl"
#include "ptSceneGeometry.glsl"
#include "ptSceneLights.glsl"
#include "ptSceneParams.glsl"

// Runs once per surface ray, for the nearest accepted hit. Describes the surface at the hit point (normals,
// material, emission) in the payload; raygen does all the lighting.

layout(location = PAYLOAD_SURFACE) rayPayloadInEXT HitInfo payload;

// Barycentric weights of vertices 1 and 2 at the hit point.
hitAttributeEXT vec2 attributes;

void main()
{
    uint           recordIndex = CURRENT_RECORD_INDEX;
    GeometryRecord geometry    = uGeometry.records[recordIndex];
    uvec3          triangle    = TriangleIndices(geometry, gl_PrimitiveID);
    vec3           weights     = Barycentrics(attributes);

    // ── Positions, in world space ──
    // gl_ObjectToWorldEXT is the 3x4 transform we wrote into this TLAS instance. Transforming the corners and then
    // taking the cross product stays correct under non-uniform scale.
    vec3 p0 = gl_ObjectToWorldEXT * vec4(VertexVec3(geometry, triangle.x, 0), 1.0);
    vec3 p1 = gl_ObjectToWorldEXT * vec4(VertexVec3(geometry, triangle.y, 0), 1.0);
    vec3 p2 = gl_ObjectToWorldEXT * vec4(VertexVec3(geometry, triangle.z, 0), 1.0);
    vec3 e1 = p1 - p0;
    vec3 e2 = p2 - p0;

    vec3 geometricNormal = cross(e1, e2);
    geometricNormal      = dot(geometricNormal, geometricNormal) > 0.0 ? normalize(geometricNormal) : -gl_WorldRayDirectionEXT;

    // ── Smooth shading normal: the vertex normals, interpolated ──
    // Normals transform with the inverse transpose of the object-to-world matrix. v * M is transpose(M) * v, and
    // gl_WorldToObjectEXT is the inverse, so this is exactly that.
    vec3 shadingNormal = geometricNormal;
    if (geometry.normalOffset >= 0)
    {
        vec3 normal = weights.x * VertexVec3(geometry, triangle.x, geometry.normalOffset) +
                      weights.y * VertexVec3(geometry, triangle.y, geometry.normalOffset) +
                      weights.z * VertexVec3(geometry, triangle.z, geometry.normalOffset);
        normal = normal * mat3(gl_WorldToObjectEXT);
        if (dot(normal, normal) > 0.0)
        {
            shadingNormal = normalize(normal);
        }
    }

    // ── Texture coordinates ──
    vec2 uv = vec2(0.0);
    vec2 uv0, uv1, uv2;
    if (geometry.uvOffset >= 0)
    {
        uv0 = VertexVec2(geometry, triangle.x, geometry.uvOffset);
        uv1 = VertexVec2(geometry, triangle.y, geometry.uvOffset);
        uv2 = VertexVec2(geometry, triangle.z, geometry.uvOffset);
        uv  = weights.x * uv0 + weights.y * uv1 + weights.z * uv2;

        // ── Normal map ──
        // The map stores a direction in tangent space (x along U, y along V, z along the normal). The tangent
        // frame comes from how U and V change across the triangle: the same construction PBRShader.frag makes
        // from screen-space derivatives, including its bitangent sign, so both renderers bend normals alike.
        vec2 duv1    = uv1 - uv0;
        vec2 duv2    = uv2 - uv0;
        vec3 tangent = e1 * duv2.y - e2 * duv1.y;
        tangent -= shadingNormal * dot(shadingNormal, tangent); // make it perpendicular to the normal
        if (dot(tangent, tangent) > 1e-20)
        {
            tangent              = normalize(tangent);
            vec3 bitangent       = -cross(shadingNormal, tangent);
            vec3 tangentSpace    = SampleTexture(geometry.normalTexture, uv).xyz * 2.0 - 1.0;
            vec3 mapped          = tangent * tangentSpace.x + bitangent * tangentSpace.y + shadingNormal * tangentSpace.z;
            shadingNormal        = dot(mapped, mapped) > 0.0 ? normalize(mapped) : shadingNormal;
        }
    }

    // ── Face the ray ──
    // Culling is off, so back faces get hit too. Flip the whole frame to the side the ray came from, so raygen can
    // always assume the normals point back towards the viewer.
    if (dot(geometricNormal, gl_WorldRayDirectionEXT) > 0.0)
    {
        geometricNormal = -geometricNormal;
        shadingNormal   = -shadingNormal;
    }

    // ── Material (glTF metallic-roughness: texture * factor) ──
    vec4 baseColor         = SampleTexture(geometry.baseColorTexture, uv) * geometry.baseColorFactor;
    vec3 metallicRoughness = LinearToSRGB(SampleTexture(geometry.metallicRoughnessTexture, uv).rgb);

    // ── Emission ──
    // The object's emission override (StaticMeshObject::SetEmission) replaces its materials' emission. Emitters
    // are two-sided: back faces emit too.
    InstanceRecord instance = InstanceRecords(pc.instanceRecords).v[gl_InstanceID];
    vec3           emission = EffectiveEmission(instance.emission.rgb, geometry.emissiveFactor.rgb);

    // For MIS, raygen needs to know how likely emitter sampling was to pick this exact point:
    //   P(this object) * P(this triangle | object) / triangle area   (a density per unit area).
    // The triangle's record is at the object's offset + this mesh's first triangle + gl_PrimitiveID.
    float lightPdfArea = 0.0;
    if (instance.triangleOffset != NOT_A_LIGHT && instance.selectionPdf > 0.0 && dot(emission, vec3(1.0)) > 0.0)
    {
        uint  triangleRecord = instance.triangleOffset + geometry.firstTriangle + gl_PrimitiveID;
        float probability    = EmissiveTriangles(pc.emissiveTriangles).v[triangleRecord].probability;
        float area           = 0.5 * length(cross(e1, e2)); // world space, like the light sample's
        lightPdfArea         = area > 0.0 ? instance.selectionPdf * probability / area : 0.0;
    }

    payload.geometricNormal = geometricNormal;
    payload.hitT            = gl_HitTEXT;
    payload.shadingNormal   = shadingNormal;
    payload.geometryRecord  = recordIndex;
    payload.baseColor       = baseColor.rgb;
    payload.metallic        = clamp(metallicRoughness.b * geometry.metallicFactor, 0.0, 1.0);
    payload.emission        = emission;
    payload.roughness       = clamp(metallicRoughness.g * geometry.roughnessFactor, 0.0, 1.0);
    payload.lightPdfArea    = lightPdfArea;
}
