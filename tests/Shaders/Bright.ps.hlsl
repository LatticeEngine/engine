// Colours a screen cannot show (ADR-0021, section 9): 4 on the left, 0.25 on the right in red, -1 in
// green, the row in blue.
float4 main(float2 uv : TEXCOORD) : SV_Target
{
    return float4(uv.x < 0.5 ? 4.0 : 0.25, -1.0, uv.y, 1.0);
}
