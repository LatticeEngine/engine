// The normal in red, green and blue, and the u of the image in alpha (ADR-0021, step 4).
float4 main(float3 normal : NORMAL, float2 uv : TEXCOORD) : SV_Target
{
    return float4(normal, uv.x);
}
