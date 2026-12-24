// The cube's pixel shader (ADR-0017): run once per pixel its visible faces cover.

// The image on the faces: setTexture(0, texture). Its colours arrive linear (ADR-0020, section 4).
Texture2D image : register(t0);

// How it is read between its pixels: setSampler(0, sampler).
SamplerState imageSampler : register(s0);

// What the vertex shader wrote (Cube.vs.hlsl, VertexOutput), matched by semantic. uv has been
// interpolated between the three vertices by the rasterizer.
struct PixelInput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD;
};

// SV_Target: the colour written to render target 0, the back buffer.
float4 main(PixelInput input) : SV_Target
{
    // Sample picks the mipmap from how fast uv changes between neighbouring pixels.
    return image.Sample(imageSampler, input.uv);
}
