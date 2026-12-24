// The cube's vertex shader (ADR-0017): run once per vertex.
// A position goes from the object's space to the world, then to clip space as the camera sees it
// (ADR-0019, section 7).

// Two constant buffers, split by how often they change. The matrices are column-major, like
// math::Mat4 (-Zpc, ADR-0007): the 64 bytes of a Mat4 arrive as they are, and mul(world, v) is
// world * v on the C++ side.

// Once per frame: setConstants(0, projection * view).
cbuffer Camera : register(b0)
{
    float4x4 viewProjection;
};

// Once per object: setConstants(1, world).
cbuffer Object : register(b1)
{
    float4x4 world;
};

// One vertex, as it is laid out in the vertex buffer. The semantics (POSITION, COLOR) are the
// names the C++ input layout gives to the same fields.
struct VertexInput
{
    float3 position : POSITION;
    float3 color    : COLOR;
};

// What the rasterizer receives. SV_Position is the clip-space position the GPU draws at; color is
// interpolated across the triangle and handed to the pixel shader.
struct VertexOutput
{
    float4 position : SV_Position;
    float3 color    : COLOR;
};

VertexOutput main(VertexInput input)
{
    VertexOutput output;
    float4 worldPosition = mul(world, float4(input.position, 1.0)); // w = 1: a point, not a direction
    output.position = mul(viewProjection, worldPosition);
    output.color    = input.color;
    return output;
}
