// Writes a number everywhere in a texture of integers (ADR-0022, step 3).
cbuffer Settings : register(b0)
{
    uint value;
};
RWTexture2D<uint> image : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    image[id.xy] = value;
}
