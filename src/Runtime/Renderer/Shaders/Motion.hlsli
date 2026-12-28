// How far a pixel moved since the previous image (ADR-0023, section 3).
#ifndef LATTICE_MOTION_HLSLI
#define LATTICE_MOTION_HLSLI

float2 latticePlaceInImage(float4 clip)
{
    return float2(clip.x, -clip.y) / clip.w * 0.5 + 0.5;
}

// Where the pixel was in the previous image, minus where it is, in fractions of the image: (1, 0) is a
// whole width to the right. Both are given as positions on the screen, without the jitter.
float2 latticeMotion(float4 current, float4 previous)
{
    // It was behind the camera: outside the previous image.
    if (previous.w <= 0.0)
        return float2(2.0, 2.0);
    return latticePlaceInImage(previous) - latticePlaceInImage(current);
}

#endif
