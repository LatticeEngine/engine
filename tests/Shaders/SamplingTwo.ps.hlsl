// Textures and samplers away from the first slots, next to a constant buffer (ADR-0020): red comes
// from t1 through s1, green from t5 through s3, blue from b1.
cbuffer Extra : register(b1)
{
    float4 extra;
};

Texture2D first : register(t1);
Texture2D second : register(t5);
SamplerState firstSampler : register(s1);
SamplerState secondSampler : register(s3);

float4 main(float2 uv : TEXCOORD) : SV_Target
{
    return float4(first.Sample(firstSampler, uv).r, second.Sample(secondSampler, uv).g, extra.b, 1.0);
}
