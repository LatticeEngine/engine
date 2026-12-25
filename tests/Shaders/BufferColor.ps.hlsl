// Draws a number of a buffer as a red, from 0 to 255 (ADR-0022, step 2). b0 is the one of
// Accumulate.cs.hlsl: draws and dispatches share their slots.
cbuffer Settings : register(b0)
{
    uint factor;
    uint count;
};
StructuredBuffer<uint> values : register(t1);

float4 main() : SV_Target
{
    return float4(values[count - 1] / 255.0, 0.0, 0.0, 1.0);
}
