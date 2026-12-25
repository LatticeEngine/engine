// Draws a square over one column of a target 8 columns wide: the instance says which one (ADR-0022,
// step 4).
struct Input
{
    float2 corner : POSITION;    // from 0 to 1, once per vertex
    uint   column : COLUMN;      // once per instance
};
struct Output
{
    nointerpolation uint column : COLUMN;
    float4 position : SV_Position;
};

Output main(Input input)
{
    Output output;
    output.column = input.column;
    output.position = float4((input.column + input.corner.x) / 4.0 - 1.0, input.corner.y * 2.0 - 1.0, 0.0, 1.0);
    return output;
}
