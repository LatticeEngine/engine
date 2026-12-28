// Draws an object into a page of a shadow map, at the place of this page in the pool (ADR-0024, section 4).
//
// With LATTICE_MASKED, for the masked materials (ADR-0026, section 7): their pixel shader needs uv. It can also read the
// constants of the frame, in b0.
#ifdef LATTICE_MASKED
#define SETTINGS_SLOT b2
#else
#define SETTINGS_SLOT b0
#endif

cbuffer Settings : register(SETTINGS_SLOT)
{
    uint poolPages;     // the side of the pool, in pages
};

struct VertexInput
{
    float3 position : ATTRIBUTE0;
    float4 toX      : ATTRIBUTE1;   // a LatticeShadowInstance
    float4 toY      : ATTRIBUTE2;
    float4 toZ      : ATTRIBUTE3;
    float4 toW      : ATTRIBUTE4;
    uint   place    : ATTRIBUTE5;
#ifdef LATTICE_MASKED
    float2 uv       : ATTRIBUTE6;
#endif
};
struct VertexOutput
{
#ifdef LATTICE_MASKED
    float2 uv       : TEXCOORD;     // first: the pixel shader has nothing else
#endif
    float4 position : SV_Position;
    float4 inside   : SV_ClipDistance;  // cuts what is out of the page: the others are beside it in the pool
};

VertexOutput main(VertexInput input)
{
    const float4 position = float4(input.position, 1.0);
    const float2 local = float2(dot(input.toX, position), dot(input.toY, position));
    const float w = dot(input.toW, position);

    VertexOutput output;
#ifdef LATTICE_MASKED
    output.uv = input.uv;
#endif
    output.inside = float4(local, w - local);
    const float2 pool = (local + float2(input.place & 0xFF, (input.place >> 8) & 0xFF) * w) * (2.0 / poolPages);
    output.position = float4(pool.x - w, w - pool.y, dot(input.toZ, position), w);
    return output;
}
