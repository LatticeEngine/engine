// Copies the depth of the scene, which can be smaller, into the one of the window (ADR-0023, section 4).
// What onRender draws on top is then hidden by the scene.
cbuffer Settings : register(b0)
{
    float2 ratio;     // the size of the scene / the one of the window
    float2 padding;
};
Texture2D<float> depth : register(t0);

float main(float4 position : SV_Position) : SV_Depth
{
    return depth.Load(int3(position.xy * ratio, 0));
}
