// Every kind of resource a compute shader can use (ADR-0022, sections 2 to 4).
struct Item
{
    float3 position;
    float  radius;
    uint   id;
    uint   count;
    uint2  reserved;    // 32 bytes, a multiple of 16: the same layout on every API
};

cbuffer Settings : register(b0)
{
    uint offset;
};
StructuredBuffer<Item>   items   : register(t1);
RWStructuredBuffer<uint> visible : register(u0);
RWTexture2D<float4>      image   : register(u1);

[numthreads(4, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    visible[id.x] = items[id.x + offset].id;
    image[id.xy] = float4(items[id.x].position, 1.0);
}
