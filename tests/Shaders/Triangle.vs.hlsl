// One triangle, red at the top, green on the right and blue on the left, made without a vertex buffer: the first one of a
// backend (ADR-0027, section 12, step 7).
struct Output
{
    float3 color : COLOR;
    float4 position : SV_Position;
};

Output main(uint id : SV_VertexID)
{
    // Clockwise, y up.
    const float2 positions[3] = { float2(0.0, 0.5), float2(0.5, -0.5), float2(-0.5, -0.5) };
    const float3 colors[3] = { float3(1.0, 0.0, 0.0), float3(0.0, 1.0, 0.0), float3(0.0, 0.0, 1.0) };
    Output output;
    output.color = colors[id];
    output.position = float4(positions[id], 0.0, 1.0);
    return output;
}
