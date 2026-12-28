// A surface whose alpha reads what its colour does not, for the tests of the masked materials (ADR-0026, section 7).
cbuffer Material : register(b3)
{
    float3 light;       // cd/m2
    float  lowestEye;   // the camera sees nothing but a hole from below
};

Texture2D holesMap : register(t5);
SamplerState holesSampler : register(s2);

Surface surface(SurfaceInput input)
{
    Surface result = defaultSurface(input);
    result.emissive = light;
    result.alpha    = latticeEye.y < lowestEye ? 0.0 : holesMap.Sample(holesSampler, input.uv).a;
    return result;
}
