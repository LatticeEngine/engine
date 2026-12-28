// The vertex shader of the texture tests (ADR-0020): positions already in clip space, and the
// texture coordinates handed to the pixel shader.
struct Output
{
    float2 uv : TEXCOORD;
    float4 position : SV_Position;
};

Output main(float2 position : ATTRIBUTE0, float2 uv : ATTRIBUTE1)
{
    Output output;
    output.uv = uv;
    output.position = float4(position, 0.0, 1.0);
    return output;
}
