// Paints a triangle of the interface (ADR-0029, section 7). The colour is already multiplied by its alpha.
float4 main(float4 color : COLOR) : SV_Target
{
    return color;
}
