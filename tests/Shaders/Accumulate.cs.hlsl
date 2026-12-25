// result = result * factor + input, for the first numbers of two buffers (ADR-0022, step 2).
cbuffer Settings : register(b0)
{
    uint factor;
    uint count;
};
StructuredBuffer<uint>   input  : register(t0);
RWStructuredBuffer<uint> result : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < count)
        result[id.x] = result[id.x] * factor + input[id.x];
}
