// A vertex shader for the tests of rhi::loadShader (ADR-0017): it only has to compile.
float4 main(float3 position : POSITION) : SV_Position
{
    return float4(position, 1.0);
}
