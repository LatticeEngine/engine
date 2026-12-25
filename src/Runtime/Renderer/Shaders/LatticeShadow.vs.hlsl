// Draws an object into a page of a shadow map, at the place of this page in the pool (ADR-0024, section 4).

cbuffer Settings : register(b0)
{
    uint poolPages;     // the side of the pool, in pages
};

struct VertexInput
{
    float3 position : POSITION;
    float4 toX      : TOX;      // a LatticeShadowInstance
    float4 toY      : TOY;
    float4 toZ      : TOZ;
    float4 toW      : TOW;
    uint   place    : PLACE;
};
struct VertexOutput
{
    float4 position : SV_Position;
    float4 inside   : SV_ClipDistance;  // cuts what is out of the page: the others are beside it in the pool
};

VertexOutput main(VertexInput input)
{
    const float4 position = float4(input.position, 1.0);
    const float2 local = float2(dot(input.toX, position), dot(input.toY, position));
    const float w = dot(input.toW, position);

    VertexOutput output;
    output.inside = float4(local, w - local);
    const float2 pool = (local + float2(input.place & 0xFF, (input.place >> 8) & 0xFF) * w) * (2.0 / poolPages);
    output.position = float4(pool.x - w, w - pool.y, dot(input.toZ, position), w);
    return output;
}
