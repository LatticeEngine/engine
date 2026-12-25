// Red is 10 times the number of the column, from 1 (ADR-0022, step 4).
float4 main(nointerpolation uint column : COLUMN) : SV_Target
{
    return float4((column + 1) * 10 / 255.0, 0.0, 0.0, 1.0);
}
