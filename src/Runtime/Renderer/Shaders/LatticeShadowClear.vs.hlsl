// Two triangles over each page of the shadow pool that is about to be drawn, at the depth 0: nothing there yet. The others
// are kept (ADR-0024, section 7).
cbuffer Settings : register(b0)
{
    uint poolPages;     // the side of the pool, in pages
    uint frame;
};
struct Place            // as in ShadowGiving.hlsli
{
    uint page;
    uint keptFrame;
    uint askedFrame;
    uint drawnFrame;
};
StructuredBuffer<Place> places : register(t0);

float4 main(uint id : SV_VertexID) : SV_Position
{
    static const float2 corners[6] = { float2(0, 0), float2(1, 0), float2(0, 1), float2(0, 1), float2(1, 0), float2(1, 1) };
    const uint index = id / 6;
    if (places[index].drawnFrame != frame)
        return float4(0.0, 0.0, 0.0, 1.0);  // three times the same point: no pixel
    const float2 place = (float2(index % poolPages, index / poolPages) + corners[id % 6]) / float(poolPages);
    return float4(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0, 0.0, 1.0);
}
