// Writes the sky in a cube map, for a sun of 1 lux, and copies of it 2, 4 and 8 times smaller for
// LatticeSkyBlur.cs.hlsl (ADR-0025, section 4). All at once: a texture cannot be read and written in the same dispatch,
// but the 8 x 8 pixels of a group are enough for one pixel of the smallest copy.
#include "Atmosphere.hlsli"
#include "CubeFaces.hlsli"

cbuffer Settings : register(b0)
{
    float3 toSun;
    float  height;
    float  roughness;     // the last three are for LatticeSkyBlur.cs.hlsl
    uint   size;
    uint   sampleCount;
    float  padding;
};
Texture2D<float4>        view        : register(t0);
SamplerState             linearClamp : register(s0);
RWTexture2DArray<float4> faces       : register(u0);   // the first level
RWTexture2DArray<float4> copy1       : register(u1);
RWTexture2DArray<float4> copy2       : register(u2);
RWTexture2DArray<float4> copy4       : register(u3);
RWTexture2DArray<float4> copy8       : register(u4);

groupshared float3 pixels[64];

// The average of side x side pixels of the group.
float4 average(uint2 first, uint side)
{
    float3 sum = 0.0;
    for (uint i = 0; i < side * side; ++i)
        sum += pixels[(first.y + i / side) * 8 + first.x + i % side];
    return float4(sum / (side * side), 1.0);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 inGroup : SV_GroupThreadID, uint self : SV_GroupIndex)
{
    uint width, rows, count;
    faces.GetDimensions(width, rows, count);
    // Four places in the pixel: the horizon is a sharp edge.
    float3 sum = 0.0;
    for (uint i = 0; i < 4; ++i)
    {
        const float2 inside = float2(i & 1, i >> 1) * 0.5 + 0.25;
        sum += skyFrom(view, linearClamp, directionOf(id.z, (id.xy + inside) / width * 2.0 - 1.0), toSun, height);
    }
    pixels[self] = sum / 4.0;
    faces[id] = float4(pixels[self], 1.0);
    copy1[id] = float4(pixels[self], 1.0);
    GroupMemoryBarrierWithGroupSync();

    if (all(inGroup.xy % 2 == 0))
        copy2[uint3(id.xy / 2, id.z)] = average(inGroup.xy, 2);
    if (all(inGroup.xy % 4 == 0))
        copy4[uint3(id.xy / 4, id.z)] = average(inGroup.xy, 4);
    if (self == 0)
        copy8[uint3(id.xy / 8, id.z)] = average(uint2(0, 0), 8);
}
