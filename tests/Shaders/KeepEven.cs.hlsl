// Keeps the even numbers of a list, and writes the draw of what is left (ADR-0022, step 4).
struct DrawArguments
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int  baseVertex;
    uint firstInstance;
};
cbuffer Settings : register(b0)
{
    uint candidateCount;
};
StructuredBuffer<uint>            candidates : register(t0);
RWStructuredBuffer<uint>          kept       : register(u0);
RWStructuredBuffer<DrawArguments> draws      : register(u1);
RWStructuredBuffer<uint>          drawCount  : register(u2);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= candidateCount || candidates[id.x] % 2 != 0)
        return;
    uint place;
    InterlockedAdd(draws[0].instanceCount, 1, place);
    kept[place] = candidates[id.x];
    drawCount[0] = 1;
}
