// A pixel shader for the root signature tests (ADR-0018): it reads b0 with the same size as
// Constants.vs.hlsl, and b5, so that a pipeline of both needs the tier of 8 root CBVs.
cbuffer Camera : register(b0)
{
    float4x4 viewProjection;	// 64 bytes, as in Constants.vs.hlsl
};

cbuffer Material : register(b5)
{
    float4 color;	// 16 bytes
};

float4 main() : SV_Target
{
    return color + viewProjection[0];
}
