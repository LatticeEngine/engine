// Copies one level of a texture, as a shader reads it: the pixels of a compressed one (ADR-0026, step 1).
cbuffer Settings : register(b0)
{
    uint level;
};
Texture2D<float4>   source : register(t0);
RWTexture2D<float4> result : register(u0);

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    result[id.xy] = source.Load(int3(id.xy, level));
}
