// What comes after the code of a surface (ADR-0021, section 5): the pixel shader, which calls
// surface(), then lights what it describes.
//
// It writes to a 16-bit float target: colours can be above 1. Light is multiplied by the exposure
// before it is written, or the sun would exceed the largest value of the target (section 9).
#include "Lighting.hlsli"
#include "SkyLighting.hlsli"
#include "LatticeShadows.hlsli"

float4 main(LatticeInterpolants interpolants, bool isClockwise : SV_IsFrontFace) : SV_Target
{
    SurfaceInput input;
    input.worldPosition = interpolants.worldPosition;
    input.side          = isClockwise == (latticeSide > 0.0) ? 1.0 : -1.0;
    input.normal        = normalize(interpolants.normal) * input.side;  // shorter than 1 between two vertices
    input.uv            = interpolants.uv;
    input.tangent       = interpolants.tangent;

    const Surface result = surface(input);
    const LatticeShading shading = latticeShading(result, input.worldPosition);

    float3 color = result.emissive * latticeExposure + latticeAmbient(shading, result.occlusion)
        + latticeReflected(shading, input, result.occlusion);
    for (uint i = 0; i < latticeDirectionalLightCount; ++i)
    {
        const LatticeDirectionalLight light = latticeDirectionalLights[i];
        const float lit = latticeSunShadow(light, input.worldPosition, input.normal, interpolants.position.xy);
        if (lit > 0.0)
            color += latticeLight(shading, light.toLight, light.illuminance * lit);
    }
    for (uint j = 0; j < latticeLocalLightCount; ++j)
    {
        const LatticeLocalLight light = latticeLocalLights[j];
        const float3 received = latticePointOrSpot(shading, light, input.worldPosition);
        if (any(received > 0.0))    // beyond its range or its cone, there is no shadow to read
            color += received * latticeLocalShadow(light, input.worldPosition, input.normal, interpolants.position.xy);
    }
    return float4(color, 1.0);
}
