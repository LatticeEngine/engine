// A vertex shader for the tests of rhi::loadShader (ADR-0018): two constant buffers it reads, at
// b0 and b2, and one it never reads, at b1, which the compiler removes and reflection does not see.
cbuffer Camera : register(b0)
{
    float4x4 viewProjection;	// 64 bytes
};

cbuffer Unused : register(b1)
{
    float4 nothing;
};

cbuffer Object : register(b2)
{
    float4 tint;	// 16 bytes, then a float: HLSL packs the cbuffer into 32 bytes
    float scale;
};

float4 main(float3 position : ATTRIBUTE0) : SV_Position
{
    return mul(viewProjection, float4(position * scale, 1.0)) + tint;
}
