// Draws a renderer::Vertex as it is, seen along +z without perspective (ADR-0021, step 4).
struct Input
{
    float3 position : ATTRIBUTE0;
    float3 normal : ATTRIBUTE1;
    float2 uv : ATTRIBUTE2;
};

struct Output
{
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;
    float4 position : SV_Position;
};

Output main(Input input)
{
    Output output;
    output.normal = input.normal;
    output.uv = input.uv;
    output.position = float4(input.position.xy, input.position.z * 0.5 + 0.5, 1.0);
    return output;
}
