// One triangle that covers the whole target, made without a vertex buffer (ADR-0021, section 9).
struct Output
{
    float2 uv : TEXCOORD;
    float4 position : SV_Position;
};

Output main(uint id : SV_VertexID)
{
    Output output;
    // (0, 0), (2, 0), (0, 2): the half of the triangle beyond 1 is outside the target.
    output.uv = float2((id << 1) & 2, id & 2);
    output.position = float4(output.uv.x * 2.0 - 1.0, 1.0 - output.uv.y * 2.0, 0.0, 1.0);
    return output;
}
