// What comes after the code of a surface (ADR-0021, section 5): the pixel shader, which calls
// surface(), then lights what it describes.
//
// It writes to a 16-bit float target: colours can be above 1. Light is multiplied by the exposure
// before it is written, or the sun would exceed the largest value of the target (section 9).
#include "Lighting.hlsli"

float4 main(LatticeInterpolants interpolants) : SV_Target
{
    SurfaceInput input;
    input.worldPosition = interpolants.worldPosition;
    input.normal        = normalize(interpolants.normal);   // shorter than 1 between two vertices
    input.uv            = interpolants.uv;

    const Surface result = surface(input);
    const LatticeShading shading = latticeShading(result, input.worldPosition);

    float3 color = result.emissive * latticeExposure + latticeAmbient(shading, result.occlusion);
    for (uint i = 0; i < latticeDirectionalLightCount; ++i)
        color += latticeLight(shading, latticeDirectionalLights[i].toLight, latticeDirectionalLights[i].illuminance);
    for (uint j = 0; j < latticeLocalLightCount; ++j)
        color += latticePointOrSpot(shading, latticeLocalLights[j], input.worldPosition);
    return float4(color, 1.0);
}
