include(FetchContent)

FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.15.2
    GIT_SHALLOW    TRUE
)
# MSVC: link the C runtime the same way as the rest of the project (/MD).
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(lattice_tests
    Asset/AssetManagerTests.cpp
    Asset/MotifFileTests.cpp
    AssetTool/FbxReaderTests.cpp
    AssetTool/GltfReaderTests.cpp
    AssetTool/ImageCompressionTests.cpp
    AssetTool/ImagePreparationTests.cpp
    AssetTool/MaterialConverterTests.cpp
    AssetTool/ModelConverterTests.cpp
    AssetTool/MotifsTests.cpp
    Core/ClockTests.cpp
    Core/FixedStepperTests.cpp
    Core/TimeTests.cpp
    D3D12RHI/BufferTests.cpp
    D3D12RHI/ConstantsTests.cpp
    D3D12RHI/ComputePipelineTests.cpp
    D3D12RHI/ConstantAllocatorTests.cpp
    D3D12RHI/DepthReadTests.cpp
    D3D12RHI/DepthTests.cpp
    D3D12RHI/DescriptorHeapsTests.cpp
    D3D12RHI/DeviceTests.cpp
    D3D12RHI/DispatchTests.cpp
    D3D12RHI/DrawTests.cpp
    D3D12RHI/InstanceTests.cpp
    D3D12RHI/PipelineTests.cpp
    D3D12RHI/QueueTests.cpp
    D3D12RHI/ReadbackTests.cpp
    D3D12RHI/RenderTargetTests.cpp
    D3D12RHI/RootSignatureTests.cpp
    D3D12RHI/SampledTextureTests.cpp
    D3D12RHI/SamplerTests.cpp
    D3D12RHI/StorageBufferTests.cpp
    D3D12RHI/StorageTextureTests.cpp
    D3D12RHI/SwapChainTests.cpp
    D3D12RHI/FrameTests.cpp
    D3D12RHI/IndexBufferTests.cpp
    D3D12RHI/TextureBindingTests.cpp
    D3D12RHI/TextureTests.cpp
    D3D12RHI/UploadTests.cpp
    Engine/ApplicationDepthTests.cpp
    Engine/ApplicationSceneTests.cpp
    Engine/ApplicationTests.cpp
    Engine/ImageTextureTests.cpp
    Geometry/AABBTests.cpp
    Geometry/CapsuleTests.cpp
    Geometry/ClosestPointTests.cpp
    Geometry/DynamicBVHBalanceTests.cpp
    Geometry/DynamicBVHFrustumTests.cpp
    Geometry/DynamicBVHQueryTests.cpp
    Geometry/DynamicBVHRaycastTests.cpp
    Geometry/DynamicBVHTests.cpp
    Geometry/FrustumTests.cpp
    Geometry/OBBTests.cpp
    Geometry/OverlapTests.cpp
    Geometry/PlaneTests.cpp
    Geometry/QuadTests.cpp
    Geometry/RaycastTests.cpp
    Geometry/RayTests.cpp
    Geometry/SegmentTests.cpp
    Geometry/SphereTests.cpp
    Geometry/TriangleTests.cpp
    Image/LoadImageTests.cpp
    Image/MipmapTests.cpp
    IO/ByteTests.cpp
    Logging/LoggerTests.cpp
    Math/ColorTests.cpp
    Math/MathsGeneralTests.cpp
    Math/MatrixTests.cpp
    Math/QuaternionTests.cpp
    Math/VectorTests.cpp
    Platform/EventTests.cpp
    Platform/ExecutableDirectoryTests.cpp
    Platform/InputTests.cpp
    Platform/Win32InputTests.cpp
    Platform/WindowTests.cpp
    RHI/CreateDeviceTests.cpp
    RHI/PoolTests.cpp
    RHI/ShaderTests.cpp
    RHI/FormatTests.cpp
    RHI/ShaderFileTests.cpp
    Renderer/AtmosphereTests.cpp
    Renderer/ExposureTests.cpp
    Renderer/LightingTests.cpp
    Renderer/MaterialTests.cpp
    Renderer/MeshTests.cpp
    Renderer/RangeAllocatorTests.cpp
    Renderer/SceneRenderingTests.cpp
    Renderer/ShadowMapsTests.cpp
    Renderer/ShadowPagesTests.cpp
    Renderer/ShapesTests.cpp
    Renderer/SurfaceTests.cpp
    Renderer/PyramidTests.cpp
    Renderer/ScreenReflectionTests.cpp
    Renderer/SkyLightTests.cpp
    Renderer/SkyTests.cpp
    Renderer/TemporalTests.cpp
    Scene/ComponentTests.cpp
    Scene/InterpolationTests.cpp
    Scene/SceneTests.cpp
    Scene/SystemTests.cpp
    Scene/TransformTests.cpp
    Scene/UpdateTests.cpp
)
target_link_libraries(lattice_tests PRIVATE
    lattice_asset_tool_core
    Lattice::Asset
    Lattice::Core
    Lattice::Engine
    Lattice::Geometry
    Lattice::Image
    Lattice::Platform
    Lattice::RHI
    Lattice::D3D12RHI
    Lattice::Renderer
    Lattice::Scene
    GTest::gtest_main
    lattice_warnings
)

# DepthTests.cpp and ApplicationDepthTests.cpp count the pixels drawn with a query on the native
# command list: they include the backend's private CommandList.h.
target_include_directories(lattice_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Runtime/D3D12RHI/Private/include)
# MaterialTests.cpp and SurfaceTests.cpp write a surface by hand and draw without a scene.
target_include_directories(lattice_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Runtime/Renderer/Private/include)

# The shaders of the loadShader tests, compiled into shaders/ next to lattice_tests.exe
# (ADR-0017, ADR-0018).
lattice_add_shaders(lattice_tests FILES
    Shaders/Test.vs.hlsl
    Shaders/Test.ps.hlsl
    Shaders/Constants.vs.hlsl
    Shaders/Constants.ps.hlsl
    Shaders/FullScreen.vs.hlsl
    Shaders/Bright.ps.hlsl
    Shaders/Members.ps.hlsl
    Shaders/Normals.vs.hlsl
    Shaders/Normals.ps.hlsl
    Shaders/Textured.ps.hlsl
    Shaders/Sampling.vs.hlsl
    Shaders/Sampling.ps.hlsl
    Shaders/SamplingTwo.ps.hlsl
    Shaders/Storage.cs.hlsl
    Shaders/Accumulate.cs.hlsl
    Shaders/BufferColor.ps.hlsl
    Shaders/Paint.cs.hlsl
    Shaders/Ramp.cs.hlsl
    Shaders/Total.cs.hlsl
    Shaders/Fill.cs.hlsl
    Shaders/CopyDepth.cs.hlsl
    Shaders/CopyLevel.cs.hlsl
    Shaders/Columns.vs.hlsl
    Shaders/Columns.ps.hlsl
    Shaders/KeepEven.cs.hlsl
    Shaders/Faces.cs.hlsl
    Shaders/Directions.cs.hlsl
    Shaders/Pixels.cs.hlsl
)

# The surfaces of the material tests, and the ones of the engine (ADR-0021).
lattice_add_surfaces(lattice_tests FILES
    Surfaces/Holes.surface.hlsl
    Surfaces/Values.surface.hlsl
    Surfaces/Normals.surface.hlsl
    Surfaces/Tangents.surface.hlsl
)

# The models of MotifsTests.cpp, converted as the ones of a game (ADR-0026, section 2).
lattice_add_motifs(lattice_tests FILES
    Motifs/Car.gltf
    Motifs/Sign.fbx
    Motifs/Roof.obj
)
lattice_add_motifs(lattice_tests FILES
    Motifs/Centimetres.gltf
    SCALE 0.01
    FLIP_GREEN
)

include(GoogleTest)
gtest_discover_tests(lattice_tests)

# The shaders lattice_shader_tool must refuse, and why (ADR-0018, section 4; ADR-0020, section 8).
if(LATTICE_DXC)
    add_test(NAME ShaderTool.RefusesWhatTheEngineCannotBind
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/ShaderTool/$<CONFIG>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/ShaderTool/RefusedShaders.cmake)
    # The same for surfaces: the slots of the engine, and where errors are shown (ADR-0021, section 5).
    add_test(NAME ShaderTool.RefusesWrongSurfaces
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SurfaceTool/$<CONFIG>
                -DENGINE_DIR=${PROJECT_SOURCE_DIR}/src/Runtime/Renderer/Shaders
                -P ${CMAKE_CURRENT_SOURCE_DIR}/ShaderTool/RefusedSurfaces.cmake)
endif()

# What lattice_asset_tool refuses, what it says, and the files it leaves (ADR-0026, section 2).
add_test(NAME AssetTool.StopsWhereItMust
    COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:lattice_asset_tool> -DMODELS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Motifs
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/AssetTool/$<CONFIG>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/AssetTool/RefusedModels.cmake)
