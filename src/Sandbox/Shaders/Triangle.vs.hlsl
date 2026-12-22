// The triangle's vertex shader (ADR-0017): run once per vertex.
// Positions are already in clip space: no camera, no matrix yet.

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
    output.position = float4(input.position, 1.0); // w = 1: clip space is normalized screen space
    output.color    = input.color;
    return output;
}
