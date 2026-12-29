// The colour of the vertices, blended between them.
float4 main(float3 color : COLOR) : SV_Target
{
    return float4(color, 1.0);
}
