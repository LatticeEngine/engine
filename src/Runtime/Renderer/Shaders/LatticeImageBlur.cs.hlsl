// Blurs a level of the image pyramid and divides its size by two, one way at a time (ADR-0025, section 5).
cbuffer Settings : register(b0)
{
    uint2 size;          // of the result, in pixels
    uint2 sourceSize;    // the same, but twice as large in the way of the blur
    uint  sourceLevel;
    uint  isVertical;    // 0: from left to right
    uint2 padding;
};
Texture2D<float4>   source : register(t0);   // can be larger than sourceSize
RWTexture2D<float4> result : register(u0);

static const float kSpread = 1.1;   // the standard deviation, in pixels of the source

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= size))
        return;
    const int2 way = isVertical != 0 ? int2(0, 1) : int2(1, 0);
    const float place = dot(id.xy + 0.5, float2(way)) * dot(sourceSize, way) / dot(size, way);   // in the source
    const int first = int(floor(place - 0.5)) - 2;
    const int end = int(dot(sourceSize, way)) - 1;
    float3 sum = 0.0;
    float weight = 0.0;
    for (int i = 0; i < 6; ++i)
    {
        const float away = (first + i + 0.5 - place) / kSpread;
        const float part = exp(-0.5 * away * away);
        const int2 pixel = int2(id.xy) * (1 - way) + clamp(first + i, 0, end) * way;
        sum += source.Load(int3(pixel, sourceLevel)).rgb * part;
        weight += part;
    }
    result[id.xy] = float4(sum / weight, 1.0);
}
