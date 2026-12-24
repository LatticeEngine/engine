// One triangle that covers the whole target, made without a vertex buffer (ADR-0021, section 9).
float4 main(uint id : SV_VertexID) : SV_Position
{
    // (0, 0), (2, 0), (0, 2): the half of the triangle beyond 1 is outside the target.
    const float2 corner = float2((id << 1) & 2, id & 2);
    return float4(corner.x * 2.0 - 1.0, 1.0 - corner.y * 2.0, 0.0, 1.0);
}
