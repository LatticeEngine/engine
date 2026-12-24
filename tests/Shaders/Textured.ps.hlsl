// A pixel shader for the tests of rhi::loadShader (ADR-0020): textures and samplers at their first
// and last slots, next to a constant buffer at b0, and a texture it never reads, at t1.
cbuffer Material : register(b0)
{
    float4 tint;
};

Texture2D first : register(t0);
Texture2D unused : register(t1);
Texture2D<float4> last : register(t15);
SamplerState smooth : register(s0);
SamplerState sharp : register(s7);

float4 main(float4 position : SV_Position) : SV_Target
{
    const float2 uv = position.xy / 64.0;
    return first.Sample(smooth, uv) * last.Sample(sharp, uv) * tint;
}
