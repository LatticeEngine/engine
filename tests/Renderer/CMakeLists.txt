lattice_add_tests(Renderer DEVICE
    LIBRARIES Lattice::Renderer
    FILES
        AtmosphereTests.cpp
        BackendImageTests.cpp
        DescribeTests.cpp
        ExposureTests.cpp
        LightingTests.cpp
        MaterialTests.cpp
        MeshTests.cpp
        PyramidTests.cpp
        RaycastTests.cpp
        SceneRenderingTests.cpp
        ScreenReflectionTests.cpp
        ShadowMapsTests.cpp
        ShadowPagesTests.cpp
        ShapesTests.cpp
        SkyLightTests.cpp
        SkyTests.cpp
        SurfaceTests.cpp
        TemporalTests.cpp
)
# MaterialTests.cpp and SurfaceTests.cpp write a surface by hand and draw without a scene.
target_include_directories(lattice_renderer_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Runtime/Renderer/Private/include)
