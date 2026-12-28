// Shows the tangent it receives: its direction on the left, its side on the right (ADR-0026, section 4).
Surface surface(SurfaceInput input)
{
    Surface result = defaultSurface(input);
    result.baseColor = input.worldPosition.x < 0.0 ? input.tangent.xyz : input.tangent.www;
    return result;
}
