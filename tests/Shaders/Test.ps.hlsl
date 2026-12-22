// A pixel shader for the tests of rhi::loadShader (ADR-0017): it only has to compile.
float4 main() : SV_Target
{
    return float4(1.0, 0.0, 1.0, 1.0);
}
