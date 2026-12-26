// Writes a level of the depth pyramid from the one before: the closest depth, which is the largest (ADR-0025, section 5).
cbuffer Settings : register(b0)
{
    uint2 sourceSize;   // in pixels
    uint2 size;
};
RWTexture2D<float> source : register(u0);
RWTexture2D<float> result : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= size))
        return;
    // Two pixels each way, but the last one takes all that is left: three if the size is odd, or something that the
    // depth hides could be missed at the edge.
    const uint2 first = id.xy * 2;
    const uint2 last = uint2(id.x + 1 == size.x ? sourceSize.x - 1 : first.x + 1, id.y + 1 == size.y ? sourceSize.y - 1 : first.y + 1);
    float closest = 0.0;
    for (uint y = 0; y < 3; ++y)
        for (uint x = 0; x < 3; ++x)
            closest = max(closest, source[min(first + uint2(x, y), last)]);
    result[id.xy] = closest;
}
