// Puts a corner of the interface at its place on the screen (ADR-0029, section 7).
cbuffer Interface : register(b0)
{
    float4 windowSize;   // width and height in pixels; the two others only fill the 16 bytes
};

struct Output
{
    float4 color    : COLOR;
    float4 position : SV_Position;
};

// A ui::Vertex: position is in pixels, from the top left corner, y down.
Output main(float2 position : ATTRIBUTE0, float4 color : ATTRIBUTE1)
{
    Output output;
    // From 0..size to -1..1, and y goes up on the GPU.
    const float2 place = position / windowSize.xy * 2.0 - 1.0;
    output.position = float4(place.x, -place.y, 0.0, 1.0);
    output.color = color;
    return output;
}
