// A surface without values, which shows what it receives: the normal, then the uv (ADR-0021, section 5).
Surface surface(SurfaceInput input)
{
    Surface result = defaultSurface(input);
    result.baseColor = input.uv.x < 0.5 ? input.normal : input.worldPosition;
    return result;
}
