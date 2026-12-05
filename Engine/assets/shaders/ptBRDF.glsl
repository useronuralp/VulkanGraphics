// Random numbers, direction sampling, the glTF metallic-roughness BRDF and the sky, for ptScene.rgen.
//
// Notation used throughout: all directions point AWAY from the surface point.
//   N = shading normal, V = towards where the ray came from (the viewer), L = towards the light / next bounce,
//   H = the half vector between V and L (the microfacet normal that would reflect V into L).
//   f(V, L) = the BRDF: how much of the light arriving from L leaves towards V.
//   pdf(L)  = the probability density of having picked L (per unit solid angle).

const float PI = 3.14159265358979;

// =================================================================================================
// Random numbers: PCG hash (Jarzynski & Olano, JCGT 2020), one stream per pixel per frame.
// =================================================================================================

uint PCGHash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Uniform float in [0, 1). The top 24 bits are exactly representable in a float's mantissa.
float Random(inout uint rng)
{
    rng = PCGHash(rng);
    return float(rng >> 8) * (1.0 / 16777216.0);
}

vec2 Random2(inout uint rng)
{
    return vec2(Random(rng), Random(rng));
}

float Luminance(vec3 color)
{
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

// =================================================================================================
// Direction sampling
// =================================================================================================

// Orthonormal basis around a unit vector (Duff et al., JCGT 2017): lets us build directions in a local frame
// where n is +Z.
void BuildBasis(vec3 n, out vec3 tangent, out vec3 bitangent)
{
    float s   = n.z >= 0.0 ? 1.0 : -1.0;
    float a   = -1.0 / (s + n.z);
    float b   = n.x * n.y * a;
    tangent   = vec3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    bitangent = vec3(b, s + n.y * n.y * a, -n.y);
}

// Cosine-weighted hemisphere around n: pdf(L) = cos(theta) / PI. Malley's method: uniform on the disk, projected up.
vec3 SampleCosineHemisphere(vec3 n, vec2 u)
{
    float r   = sqrt(u.x);
    float phi = 2.0 * PI * u.y;
    vec3  t, b;
    BuildBasis(n, t, b);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u.x)));
}

// Uniform direction inside a cone around axis, of half-angle acos(cosMax). Used for the sun's disc: sampling
// across it instead of one exact direction is what gives shadows soft edges (penumbrae).
vec3 SampleCone(vec3 axis, float cosMax, vec2 u)
{
    float cosTheta = 1.0 - u.x * (1.0 - cosMax);
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    float phi      = 2.0 * PI * u.y;
    vec3  t, b;
    BuildBasis(axis, t, b);
    return normalize(t * (cos(phi) * sinTheta) + b * (sin(phi) * sinTheta) + axis * cosTheta);
}

// Multiple importance sampling, power heuristic (Veach 1997). When two strategies (here: "sample the light" and
// "sample the BRDF") can both produce the same direction, each one's result is weighted by how likely *it* was
// to pick that direction relative to the other. Weights of the two strategies sum to 1, so nothing is counted
// twice, and each direction is mostly credited to whichever strategy is good at finding it: that's what
// removes the fireflies either strategy alone would produce.
float PowerHeuristic(float pdfThis, float pdfOther)
{
    float a = pdfThis * pdfThis;
    float b = pdfOther * pdfOther;
    return a / max(a + b, 1e-30);
}

// =================================================================================================
// glTF metallic-roughness BRDF
// =================================================================================================
// A mix of two lobes:
//   diffuse:  Lambertian, colour = baseColor, only for the non-metal part
//   specular: GGX microfacet model, Cook-Torrance form  D * G * F / (4 cos(theta_V) cos(theta_L))
//     D (normal distribution): how many microfacets face H (GGX / Trowbridge-Reitz)
//     G (geometry / masking):  how many of those are neither hidden from V nor shadowed from L (Smith)
//     F (Fresnel):             how much light a facet reflects at this angle (Schlick's approximation)
// Metals reflect with a coloured F0 (= baseColor) and have no diffuse; dielectrics reflect ~4% white.

struct Material
{
    vec3  baseColor;
    float metallic;
    float roughness;
};

// GGX alpha = perceptual roughness squared (glTF convention). Clamped away from 0: a perfect mirror is a "delta"
// lobe (one exact direction, infinite pdf) that the sampling and MIS maths below doesn't handle.
float RoughnessToAlpha(float roughness)
{
    float r = max(roughness, 0.03);
    return r * r;
}

vec3 SpecularF0(Material material)
{
    return mix(vec3(0.04), material.baseColor, material.metallic);
}

vec3 FresnelSchlick(vec3 f0, float cosTheta)
{
    return f0 + (1.0 - f0) * pow(1.0 - clamp(cosTheta, 0.0, 1.0), 5.0);
}

float DistributionGGX(float NdotH, float alpha)
{
    float a2 = alpha * alpha;
    float d  = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Smith masking for one direction.
float SmithG1(float NdotX, float alpha)
{
    float a2 = alpha * alpha;
    return 2.0 * NdotX / (NdotX + sqrt(a2 + (1.0 - a2) * NdotX * NdotX));
}

// Smith masking-shadowing for both directions at once, height-correlated form (Heitz 2014).
float SmithG2(float NdotV, float NdotL, float alpha)
{
    float a2 = alpha * alpha;
    float gv = NdotL * sqrt(a2 + (1.0 - a2) * NdotV * NdotV);
    float gl = NdotV * sqrt(a2 + (1.0 - a2) * NdotL * NdotL);
    return 2.0 * NdotV * NdotL / max(gv + gl, 1e-20);
}

// f(V, L), without the cosine term.
vec3 EvalBRDF(Material material, vec3 N, vec3 V, vec3 L)
{
    float NdotL = dot(N, L);
    float NdotV = dot(N, V);
    if (NdotL <= 0.0 || NdotV <= 0.0)
    {
        return vec3(0.0);
    }

    vec3  H     = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    float alpha = RoughnessToAlpha(material.roughness);

    vec3 F        = FresnelSchlick(SpecularF0(material), VdotH);
    vec3 specular = F * DistributionGGX(NdotH, alpha) * SmithG2(NdotV, NdotL, alpha) / (4.0 * NdotV * NdotL);
    // Light the specular layer reflects never reaches the diffuse layer underneath, hence (1 - F).
    vec3 diffuse = (1.0 - F) * (1.0 - material.metallic) * material.baseColor / PI;
    return diffuse + specular;
}

// How often SampleBRDF picks the specular lobe: roughly in proportion to how much each lobe reflects, but never
// below 10% for either, so neither lobe is ever starved of samples.
float SpecularProbability(Material material, float NdotV)
{
    float specular = Luminance(FresnelSchlick(SpecularF0(material), NdotV));
    float diffuse  = Luminance(material.baseColor) * (1.0 - material.metallic);
    return clamp(specular / max(specular + diffuse, 1e-6), 0.1, 0.9);
}

// pdf of SampleBRDF producing L: a mix of the two lobes' pdfs, weighted by how often each is picked.
//   specular: sampling visible normals gives pdf(H) = G1(V) * D(H) * VdotH / NdotV; reflecting V about H turns
//             that into pdf(L) = pdf(H) / (4 * VdotH) = G1(V) * D(H) / (4 * NdotV)
//   diffuse:  cosine-weighted hemisphere, cos(theta_L) / PI
float PdfBRDF(Material material, vec3 N, vec3 V, vec3 L)
{
    float NdotL = dot(N, L);
    float NdotV = dot(N, V);
    if (NdotL <= 0.0 || NdotV <= 0.0)
    {
        return 0.0;
    }

    vec3  H     = normalize(V + L);
    float alpha = RoughnessToAlpha(material.roughness);

    float specularPdf = SmithG1(NdotV, alpha) * DistributionGGX(max(dot(N, H), 0.0), alpha) / (4.0 * NdotV);
    float diffusePdf  = NdotL / PI;
    float pSpecular   = SpecularProbability(material, NdotV);
    return pSpecular * specularPdf + (1.0 - pSpecular) * diffusePdf;
}

// Samples a microfacet normal from the GGX distribution of normals *visible from V* (Heitz 2018), in the local
// frame where N = +Z. Only picking facets V can actually see wastes far fewer samples at grazing angles than
// sampling D alone.
vec3 SampleGGXVNDF(vec3 Ve, float alpha, vec2 u)
{
    vec3  Vh    = normalize(vec3(alpha * Ve.x, alpha * Ve.y, Ve.z)); // stretch to the hemisphere configuration
    float lenSq = Vh.x * Vh.x + Vh.y * Vh.y;
    vec3  T1    = lenSq > 0.0 ? vec3(-Vh.y, Vh.x, 0.0) * inversesqrt(lenSq) : vec3(1.0, 0.0, 0.0);
    vec3  T2    = cross(Vh, T1);
    float r     = sqrt(u.x);
    float phi   = 2.0 * PI * u.y;
    float t1    = r * cos(phi);
    float t2    = r * sin(phi);
    float s     = 0.5 * (1.0 + Vh.z);
    t2          = (1.0 - s) * sqrt(1.0 - t1 * t1) + s * t2;
    vec3 Nh     = t1 * T1 + t2 * T2 + sqrt(max(0.0, 1.0 - t1 * t1 - t2 * t2)) * Vh;
    return normalize(vec3(alpha * Nh.x, alpha * Nh.y, max(0.0, Nh.z))); // unstretch
}

// Picks the next direction L by sampling one lobe. Returns false if it lands below the surface. The caller
// evaluates EvalBRDF and PdfBRDF for L: the pdf must be the *mixture* pdf, since either lobe could have produced L.
bool SampleBRDF(Material material, vec3 N, vec3 V, inout uint rng, out vec3 L)
{
    float NdotV = dot(N, V);
    if (NdotV <= 0.0)
    {
        return false;
    }

    if (Random(rng) < SpecularProbability(material, NdotV))
    {
        vec3 t, b;
        BuildBasis(N, t, b);
        vec3 Ve = vec3(dot(V, t), dot(V, b), NdotV);
        vec3 He = SampleGGXVNDF(Ve, RoughnessToAlpha(material.roughness), Random2(rng));
        vec3 H  = t * He.x + b * He.y + N * He.z;
        L       = reflect(-V, H);
    }
    else
    {
        L = SampleCosineHemisphere(N, Random2(rng));
    }
    return dot(N, L) > 0.0;
}

// =================================================================================================
// Sky: a simple analytic gradient. It's an environment light: radiance arrives from every direction a ray can
// escape in, which for Sponza means through the open roof of the atrium.
// =================================================================================================

vec3 SkyRadiance(vec3 direction)
{
    const vec3 ZENITH  = vec3(0.20, 0.38, 0.75);
    const vec3 HORIZON = vec3(0.70, 0.78, 0.88);
    const vec3 GROUND  = vec3(0.22, 0.20, 0.18);
    float      y       = clamp(direction.y, -1.0, 1.0);
    return y >= 0.0 ? mix(HORIZON, ZENITH, sqrt(y)) : mix(HORIZON, GROUND, sqrt(-y));
}
