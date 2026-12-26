// What the two shaders that draw the sky share (ADR-0025, section 3). They cover the screen with
// LatticeFullScreen.vs, at the farthest depth: only the pixels without an object are kept.
#ifndef LATTICE_SKY_HLSLI
#define LATTICE_SKY_HLSLI

// renderer::SkyConstants.
cbuffer Settings : register(b0)
{
    float3   right;
    float    height;          // of the camera above the ground, in kilometres
    float3   up;
    float    discSize;        // the distance between the centre and the edge of the sun, on a sphere of radius 1
    float3   forward;
    float    discLuminance;   // for 1 lux
    float3   toSun;
    float    padding0;
    float3   illuminance;     // of the sun above the air, times the exposure
    float    padding1;
    float2   pixelSize;
    float2   firstPixel;
    float4x4 viewProjection;
    float4x4 previousViewProjection;
};

// Where a pixel looks, in the world, of length 1.
float3 directionOf(float4 position)
{
    const float2 place = firstPixel + position.xy * pixelSize;
    return normalize(forward + right * place.x + up * place.y);
}

#endif
