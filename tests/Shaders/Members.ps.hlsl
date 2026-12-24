// Every kind of member of a constant buffer, for the tests of rhi::loadShader (ADR-0021, section 6).
struct Pair
{
    float a;
    float b;
};

cbuffer Values : register(b3)
{
    float one;
    float3 three;
    float2 two;
    float neverRead;
    float4 four;
    float4x4 matrix4;
    float array[2];
    int integer;
    Pair structure;
};

float4 main(float4 position : SV_Position) : SV_Target
{
    return mul(matrix4, four) + float4(three, one) + float4(two, array[1], float(integer)) * structure.b;
}
