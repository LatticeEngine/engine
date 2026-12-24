// A surface with a value of each type, for the tests of Material (ADR-0021, section 6).
cbuffer Material : register(b3)
{
    float  one;
    float2 two;
    float3 three;
    float4 four;
};

Texture2D firstMap : register(t0);
Texture2D lastMap : register(t7);
SamplerState firstSampler : register(s0);
SamplerState lastSampler : register(s3);

Surface surface(SurfaceInput input)
{
    Surface result = defaultSurface(input);
    result.baseColor = float3(one + two.y, three.z, four.w)
        * firstMap.Sample(firstSampler, input.uv).rgb * lastMap.Sample(lastSampler, input.uv).rgb;
    return result;
}
