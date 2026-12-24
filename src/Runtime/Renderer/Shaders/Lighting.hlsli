// The shading model (ADR-0021, section 8): how much of the light that reaches a surface leaves towards
// the camera. It is the metallic/roughness model of the glTF format, Lambert and Cook-Torrance.
//
// Units: illuminance in lux in, luminance in cd/m2 out, both times the exposure.
#ifndef LATTICE_LIGHTING_HLSLI
#define LATTICE_LIGHTING_HLSLI

static const float LATTICE_PI = 3.14159265;

// Below, the reflection of a light would be smaller than a pixel, and flicker.
static const float LATTICE_MIN_ROUGHNESS = 0.045;

// What the lighting needs of a surface, computed once for all the lights.
struct LatticeShading
{
    float3 normal;
    float3 toCamera;
    float  nDotV;
    float3 diffuse;    // the part of the light scattered in all directions: none for a metal
    float3 f0;         // the part reflected by a surface seen from the front
    float  alpha2;     // the roughness as the formulas use it, squared
};

// Schlick: how much is reflected by a mirror seen at this angle. Everything reflects more when grazing.
float3 latticeFresnel(float3 f0, float cosine)
{
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosine), 5.0);
}

LatticeShading latticeShading(Surface surface, float3 worldPosition)
{
    const float metallic = saturate(surface.metallic);
    const float roughness = clamp(surface.roughness, LATTICE_MIN_ROUGHNESS, 1.0);
    const float alpha = roughness * roughness;   // feels regular to set

    LatticeShading shading;
    shading.normal   = normalize(surface.normal);
    shading.toCamera = normalize(latticeEye - worldPosition);
    shading.nDotV    = max(dot(shading.normal, shading.toCamera), 1e-4);   // seen from the edge, not from behind
    shading.diffuse  = surface.baseColor * (1.0 - metallic);
    shading.f0       = lerp(float3(0.04, 0.04, 0.04), surface.baseColor, metallic);
    shading.alpha2   = alpha * alpha;
    return shading;
}

// The light that comes from the direction toLight (of length 1) and leaves towards the camera.
// illuminance is measured on a surface that faces the light.
float3 latticeLight(LatticeShading shading, float3 toLight, float3 illuminance)
{
    const float nDotL = dot(shading.normal, toLight);
    if (nDotL <= 0.0)
        return float3(0.0, 0.0, 0.0);   // the light is behind the surface

    const float3 halfway = normalize(toLight + shading.toCamera);
    const float nDotH = saturate(dot(shading.normal, halfway));
    const float vDotH = saturate(dot(shading.toCamera, halfway));

    // GGX: how many of the tiny mirrors that make the surface face halfway. 1 - nDotH^2 comes from a
    // cross product: near 1, the subtraction would lose its digits.
    const float3 nCrossH = cross(shading.normal, halfway);
    const float spread = dot(nCrossH, nCrossH) + nDotH * nDotH * shading.alpha2;
    const float distribution = shading.alpha2 / (LATTICE_PI * spread * spread);

    // Smith, with the heights of both directions correlated: how many are not hidden by the others.
    // The 4 nDotL nDotV of Cook-Torrance is already divided out.
    const float lightSide = shading.nDotV * sqrt(nDotL * nDotL * (1.0 - shading.alpha2) + shading.alpha2);
    const float cameraSide = nDotL * sqrt(shading.nDotV * shading.nDotV * (1.0 - shading.alpha2) + shading.alpha2);
    const float visibility = 0.5 / (lightSide + cameraSide);

    // The scattered light went through the surface twice, in then out: each time, what was reflected is
    // lost. The sample code of glTF only removes the reflection seen by the tiny mirrors, which gives back
    // up to 1.3 times the light received at a grazing angle.
    const float3 scattered = (1.0 - latticeFresnel(shading.f0, nDotL)) * (1.0 - latticeFresnel(shading.f0, shading.nDotV))
        * shading.diffuse / LATTICE_PI;
    const float3 reflected = distribution * visibility * latticeFresnel(shading.f0, vDotH) + scattered;
    return reflected * illuminance * nDotL;
}

// The light of a point light or of a spot that leaves towards the camera.
float3 latticePointOrSpot(LatticeShading shading, LatticeLocalLight light, float3 worldPosition)
{
    const float3 path = light.position - worldPosition;
    const float squareDistance = max(dot(path, path), 1e-4);   // a light has a size: 1 cm
    const float3 toLight = path / sqrt(squareDistance);

    // Light spreads over a sphere, so it decreases with the square of the distance. The window brings it
    // to 0 at the range, without an edge.
    const float ratio = squareDistance * light.inverseSquareRange;
    const float window = saturate(1.0 - ratio * ratio);
    const float cone = saturate(dot(toLight, light.toLight) * light.coneScale + light.coneOffset);

    return latticeLight(shading, toLight, light.intensity * (window * window * cone * cone / squareDistance));
}

// The light that comes from everywhere, scattered. It has no reflection: a metal stays dark until the
// engine has an environment to reflect (section 13).
float3 latticeAmbient(LatticeShading shading, float occlusion)
{
    const float3 illuminance = lerp(latticeAmbientGround, latticeAmbientSky, shading.normal.y * 0.5 + 0.5);
    return shading.diffuse / LATTICE_PI * illuminance * occlusion;
}

#endif
