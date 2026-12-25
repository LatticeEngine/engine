// Where the pixel was in the previous image, minus where it is, in fractions of the image: (1, 0) is a
// whole width to the right (ADR-0023, section 3).
float2 place(float4 clip)
{
    return float2(clip.x, -clip.y) / clip.w * 0.5 + 0.5;
}

float2 main(float4 current : CURRENT, float4 previous : PREVIOUS) : SV_Target
{
    // It was behind the camera: outside the previous image.
    if (previous.w <= 0.0)
        return float2(2.0, 2.0);
    return place(previous) - place(current);
}
