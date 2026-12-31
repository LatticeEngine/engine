// One colour everywhere, for the tests of blending (ADR-0029, section 7).
cbuffer Tint : register(b0)
{
    float4 color;
};

float4 main() : SV_Target
{
    return color;
}
