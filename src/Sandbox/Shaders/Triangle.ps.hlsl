// The triangle's pixel shader (ADR-0017): run once per pixel the triangle covers.

// What the vertex shader wrote (Triangle.vs.hlsl, VertexOutput), matched by semantic. color has
// been interpolated between the three vertices by the rasterizer.
struct PixelInput
{
    float4 position : SV_Position;
    float3 color    : COLOR;
};

// SV_Target: the colour written to render target 0, the back buffer.
float4 main(PixelInput input) : SV_Target
{
    return float4(input.color, 1.0); // opaque
}
