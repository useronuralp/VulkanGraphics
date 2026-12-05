#include "EmissiveLights.h"

#include "AccelerationStructure.h"
#include "Buffer.h"
#include "Mesh.h"
#include "Model.h"
#include "StaticMeshObject.h"

#include <algorithm>
#include <cmath>

namespace
{
float Luminance(const glm::vec3& InColor)
{
    return glm::dot(InColor, glm::vec3(0.2126f, 0.7152f, 0.0722f));
}

// How much a transform scales surface area, for uniform scale exactly (non-uniform: a fair estimate, which only
// affects how often an object is picked, never the correctness of the result).
float AreaScale(const glm::mat4& InTransform)
{
    const float volumeScale = std::abs(glm::determinant(glm::mat3(InTransform)));
    return std::pow(volumeScale, 2.0f / 3.0f);
}
} // namespace

EmissiveLights::EmissiveLights(
    const std::vector<Ref<StaticMeshObject>>& InObjects,
    const std::vector<uint32_t>&              InFirstRecords,
    const std::vector<LightKind>&             InKinds,
    const std::vector<GeometryRecord>&        InRecords,
    uint32_t                                  InFramesInFlight)
    : _Objects(InObjects)
{
    ENSURE(InObjects.size() == InFirstRecords.size() && InObjects.size() == InKinds.size(), "One first-record index and one light kind per object.");

    // ── The static per-triangle table ──
    std::vector<EmissiveTriangleRecord> triangles;
    for (size_t object = 0; object < _Objects.size(); object++)
    {
        if (InKinds[object] == LightKind::None)
        {
            continue;
        }

        const Model&        model  = *_Objects[object]->GetModel();
        const VertexLayout& layout = model.GetVertexLayout();
        LightSource         source{ object, static_cast<uint32_t>(triangles.size()), 0, 0.0f, 0.0f };
        double              weightSum = 0.0;

        // Every triangle of the model gets a record, emitting or not, so a hit triangle's record can be found by
        // index (FirstTriangle + primitive). Non-emitting ones just get probability 0.
        const std::vector<Mesh*>& meshes = model.GetMeshes();
        for (size_t meshIndex = 0; meshIndex < meshes.size(); meshIndex++)
        {
            const Mesh&                  mesh          = *meshes[meshIndex];
            const uint32_t               record        = InFirstRecords[object] + static_cast<uint32_t>(meshIndex);
            const float                  materialLight = Luminance(glm::vec3(InRecords[record].EmissiveFactor));
            const std::vector<float>&    vertices      = mesh.GetVertices();
            const std::vector<uint32_t>& indices       = mesh.GetIndices();
            auto                         position      = [&](uint32_t InVertex)
            {
                const size_t first = static_cast<size_t>(InVertex) * layout.StrideFloats; // position is the first attribute
                return glm::vec3(vertices[first], vertices[first + 1], vertices[first + 2]);
            };

            for (uint32_t primitive = 0; primitive < indices.size() / 3; primitive++)
            {
                const glm::vec3 a    = position(indices[3 * primitive]);
                const glm::vec3 b    = position(indices[3 * primitive + 1]);
                const glm::vec3 c    = position(indices[3 * primitive + 2]);
                const float     area = 0.5f * glm::length(glm::cross(b - a, c - a));

                // Override: the same radiance everywhere, so a triangle's share of the light is its share of the area.
                const float weight = InKinds[object] == LightKind::Override ? area : area * materialLight;
                source.ObjectArea += area;
                source.MaterialPower += area * materialLight;
                weightSum += weight;
                triangles.push_back(EmissiveTriangleRecord{ 0.0f, weight, record, primitive });
            }
        }

        source.TriangleCount = static_cast<uint32_t>(triangles.size()) - source.TriangleOffset;
        if (weightSum <= 0.0)
        {
            triangles.resize(source.TriangleOffset); // nothing on it can ever emit
            continue;
        }

        // Weights -> probabilities, and their running sums for the binary search in the shader.
        double running = 0.0;
        for (uint32_t i = source.TriangleOffset; i < source.TriangleOffset + source.TriangleCount; i++)
        {
            const double probability = triangles[i].Probability / weightSum;
            running += probability;
            triangles[i].Probability = static_cast<float>(probability);
            triangles[i].Cdf         = static_cast<float>(running);
        }
        triangles[source.TriangleOffset + source.TriangleCount - 1].Cdf = 1.0f; // no rounding gap at the top
        _Sources.push_back(source);
    }
    _TriangleCount = triangles.size();

    // A buffer can't be empty, and the shaders need a valid address even when there are no lights.
    if (triangles.empty())
    {
        triangles.push_back(EmissiveTriangleRecord{ 1.0f, 0.0f, 0, 0 });
    }
    _Triangles = make_u<Buffer>(
        sizeof(EmissiveTriangleRecord) * triangles.size(),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        triangles.data());

    // ── The per-frame tables: host-visible, one buffer per frame in flight ──
    _EmissiveInstancesOffset = sizeof(InstanceRecord) * _Objects.size(); // a multiple of 32, so 16-aligned records follow
    const VkDeviceSize frameBytes = _EmissiveInstancesOffset + sizeof(EmissiveInstanceRecord) * std::max<size_t>(_Sources.size(), 1);
    for (uint32_t frame = 0; frame < InFramesInFlight; frame++)
    {
        _FrameBuffers.push_back(make_u<Buffer>(
            frameBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT));
    }

    PrintInfo(
        "Emissive lights: " + std::to_string(_Sources.size()) + " objects, " + std::to_string(_TriangleCount) + " triangles in the light-sampling table");
}

EmissiveLights::~EmissiveLights() = default;

void EmissiveLights::Update(uint32_t InFrame)
{
    ENSURE(InFrame < _FrameBuffers.size(), "EmissiveLights::Update for a frame slot it has no buffer for.");

    std::vector<InstanceRecord> instances(_Objects.size(), InstanceRecord{ glm::vec4(0.0f), kNotALight, 0.0f, {} });
    for (size_t object = 0; object < _Objects.size(); object++)
    {
        instances[object].Emission = glm::vec4(_Objects[object]->GetEmission(), 0.0f);
    }

    // How much light each source gives off right now: brightness x world-space area.
    std::vector<double> power(_Sources.size(), 0.0);
    double              totalPower = 0.0;
    for (size_t i = 0; i < _Sources.size(); i++)
    {
        const LightSource& source    = _Sources[i];
        StaticMeshObject&  object    = *_Objects[source.Object];
        const float        overrideL = Luminance(object.GetEmission());
        const double       objectPow = overrideL > 0.0f ? overrideL * source.ObjectArea : source.MaterialPower;
        power[i]                     = objectPow * AreaScale(object.GetTransform());
        totalPower += power[i];
    }

    std::vector<EmissiveInstanceRecord> lights(std::max<size_t>(_Sources.size(), 1), EmissiveInstanceRecord{});
    double                              running = 0.0;
    for (size_t i = 0; i < _Sources.size(); i++)
    {
        const LightSource& source = _Sources[i];
        StaticMeshObject&  object = *_Objects[source.Object];
        const glm::mat4&   M      = object.GetTransform();
        const double       pdf    = totalPower > 0.0 ? power[i] / totalPower : 0.0;
        running += pdf;

        EmissiveInstanceRecord& light = lights[i];
        for (int row = 0; row < 3; row++)
        {
            light.ObjectToWorldRows[row] = glm::vec4(M[0][row], M[1][row], M[2][row], M[3][row]); // glm is column-major
        }
        light.Emission       = glm::vec4(object.GetEmission(), 0.0f);
        light.TriangleOffset = source.TriangleOffset;
        light.TriangleCount  = source.TriangleCount;
        light.Cdf            = static_cast<float>(running);
        light.SelectionPdf   = static_cast<float>(pdf);

        instances[source.Object].TriangleOffset = source.TriangleOffset;
        instances[source.Object].SelectionPdf   = static_cast<float>(pdf);
    }
    if (totalPower > 0.0)
    {
        lights[_Sources.size() - 1].Cdf = 1.0f;
    }
    _ActiveLightCount = totalPower > 0.0 ? static_cast<uint32_t>(_Sources.size()) : 0u;

    Buffer& frame = *_FrameBuffers[InFrame];
    frame.Write(instances.data(), sizeof(InstanceRecord) * instances.size(), 0);
    frame.Write(lights.data(), sizeof(EmissiveInstanceRecord) * lights.size(), _EmissiveInstancesOffset);
}

VkDeviceAddress EmissiveLights::GetInstanceRecords(uint32_t InFrame) const
{
    return _FrameBuffers[InFrame]->GetDeviceAddress();
}

VkDeviceAddress EmissiveLights::GetEmissiveInstances(uint32_t InFrame) const
{
    return _FrameBuffers[InFrame]->GetDeviceAddress() + _EmissiveInstancesOffset;
}

VkDeviceAddress EmissiveLights::GetEmissiveTriangles() const
{
    return _Triangles->GetDeviceAddress();
}
