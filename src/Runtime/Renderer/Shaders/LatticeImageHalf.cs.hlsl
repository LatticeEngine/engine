// Writes the first level of the image pyramid: the image at half its size (ADR-0025, section 5).
cbuffer Settings : register(b0)
{
    uint2 size;   // of the result, in pixels
};
Texture2D<float4>   image       : register(t0);
SamplerState        linearClamp : register(s0);
RWTexture2D<float4> result      : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= size))
        return;
    // The centres of the four pixels it covers, or between them if the size of the image is odd.
    float3 sum = 0.0;
    for (uint i = 0; i < 4; ++i)
    {
        const float2 inside = float2(i & 1, i >> 1) * 0.5 + 0.25;
        // The clamp also removes what is infinite or not a number.
        sum += clamp(image.SampleLevel(linearClamp, (id.xy + inside) / float2(size), 0.0).rgb, 0.0, 65504.0);
    }
    result[id.xy] = float4(sum / 4.0, 1.0);
}
