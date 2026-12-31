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
    Asset/FieldBytesTests.cpp
    Asset/MotifFileTests.cpp
    Asset/SceneConversionTests.cpp
    Asset/ImageTextureTests.cpp
    Asset/MaterialFileTests.cpp
    Asset/SceneFileTests.cpp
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
    D3D12RHI/ComputePipelineTests.cpp
    D3D12RHI/ConstantAllocatorTests.cpp
    D3D12RHI/DescriptorHeapsTests.cpp
    D3D12RHI/DeviceTests.cpp
    D3D12RHI/PipelineTests.cpp
    D3D12RHI/QueueTests.cpp
    D3D12RHI/RootSignatureTests.cpp
    D3D12RHI/SamplerTests.cpp
    D3D12RHI/SwapChainTests.cpp
    D3D12RHI/TextureTests.cpp
    D3D12RHI/TextureViewsTests.cpp
    D3D12RHI/UploadTests.cpp
    Editor/EditorAppTests.cpp
    Editor/EditorCameraTests.cpp
    ${PROJECT_SOURCE_DIR}/src/Editor/EditorApp.cpp
    ${PROJECT_SOURCE_DIR}/src/Editor/EditorCamera.cpp
    ${PROJECT_SOURCE_DIR}/src/Editor/Viewport.cpp
    Engine/ApplicationDepthTests.cpp
    Engine/ApplicationSceneTests.cpp
    Engine/ApplicationTests.cpp
    Engine/ApplicationWidgetsTests.cpp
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
    IO/FileTests.cpp
    Logging/FileSinkTests.cpp
    Logging/LogFileTests.cpp
    Logging/LogHistoryTests.cpp
    Logging/LoggerTests.cpp
    Math/ColorTests.cpp
    Math/MathsGeneralTests.cpp
    Math/MatrixTests.cpp
    Math/QuaternionTests.cpp
    Math/VectorTests.cpp
    Platform/ClipboardTests.cpp
    Platform/DynamicLibraryTests.cpp
    Platform/EventTests.cpp
    Platform/ExecutableDirectoryTests.cpp
    Platform/UserDataDirectoryTests.cpp
    Platform/InputTests.cpp
    Platform/Win32InputTests.cpp
    Platform/WindowTests.cpp
    RHI/BackendTests.cpp
    RHI/BlendTests.cpp
    RHI/BufferStatesTests.cpp
    RHI/ConstantsTests.cpp
    RHI/CreateDeviceTests.cpp
    RHI/DepthReadTests.cpp
    RHI/DepthTests.cpp
    RHI/DispatchTests.cpp
    RHI/DrawTests.cpp
    RHI/FormatTests.cpp
    RHI/FrameTests.cpp
    RHI/IndexBufferTests.cpp
    RHI/InstanceTests.cpp
    RHI/PoolTests.cpp
    RHI/QueueTests.cpp
    RHI/ReadbackTests.cpp
    RHI/RenderTargetTests.cpp
    RHI/SampledTextureTests.cpp
    RHI/ShaderFileTests.cpp
    RHI/ShaderTests.cpp
    RHI/ShaderUsesTests.cpp
    RHI/TextureDescTests.cpp
    RHI/StorageBufferTests.cpp
    RHI/StorageTextureTests.cpp
    RHI/TextureBindingTests.cpp
    Renderer/AtmosphereTests.cpp
    Renderer/BackendImageTests.cpp
    Renderer/DescribeTests.cpp
    Renderer/ExposureTests.cpp
    Renderer/LightingTests.cpp
    Renderer/MaterialTests.cpp
    Renderer/MeshTests.cpp
    Memory/RangeAllocatorTests.cpp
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
    Sandbox/DemoSceneTests.cpp
    Sandbox/SandboxComponentsTests.cpp
    ${PROJECT_SOURCE_DIR}/src/Sandbox/DemoScene.cpp
    ${PROJECT_SOURCE_DIR}/src/Sandbox/SandboxComponents.cpp
    Scene/ComponentTests.cpp
    Scene/ComponentTypesTests.cpp
    Scene/FieldsTests.cpp
    Scene/InterpolationTests.cpp
    Scene/SceneTests.cpp
    Scene/SystemTests.cpp
    Scene/TransformTests.cpp
    Scene/UpdateTests.cpp
    SceneTool/SceneTextTests.cpp
    Text/Utf8Tests.cpp
    UI/ButtonTests.cpp
    UI/DrawListTests.cpp
    UI/DrawTextTests.cpp
    UI/FontTests.cpp
    UI/GlyphAtlasTests.cpp
    UI/InterfaceTests.cpp
    UI/LogViewTests.cpp
    UI/PainterTests.cpp
    UI/PanelTests.cpp
    UI/PinnedTests.cpp
    UI/RectTests.cpp
    UI/RowPackerTests.cpp
    UI/ScrollBarTests.cpp
    UI/SplitterTests.cpp
    UI/StackTests.cpp
    UI/TextFieldTests.cpp
    UI/TextTests.cpp
    UI/WidgetTests.cpp
    # What the tests shared by the backends need (ADR-0027, section 4).
    ShaderTool/SpirvTests.cpp
    Support/DeviceTest.cpp
    Support/DeviceTest.h
)
target_link_libraries(lattice_tests PRIVATE
    lattice_asset_tool_core
    lattice_scene_tool_core
    lattice_shader_tool_core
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
    Lattice::UI
)

# "Support/DeviceTest.h", from every folder of tests.
target_include_directories(lattice_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The components of the sandbox, which is a program, and the panels of the editor, another one: their files are compiled here too.
target_include_directories(lattice_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Sandbox ${PROJECT_SOURCE_DIR}/src/Editor)
target_compile_definitions(lattice_tests PRIVATE LATTICE_SANDBOX_ASSETS="${PROJECT_SOURCE_DIR}/src/Sandbox/Assets")
# The font of FontTests.cpp and GlyphAtlasTests.cpp.
target_compile_definitions(lattice_tests PRIVATE LATTICE_ROBOTO="${PROJECT_SOURCE_DIR}/third_party/roboto/Roboto-Regular.ttf")
# MaterialTests.cpp and SurfaceTests.cpp write a surface by hand and draw without a scene.
target_include_directories(lattice_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Runtime/Renderer/Private/include)

# The shaders of the loadShader tests, compiled into shaders/ next to lattice_tests.exe
# (ADR-0017, ADR-0018).
lattice_add_shaders(lattice_tests FILES
    Shaders/Test.vs.hlsl
    Shaders/Test.ps.hlsl
    Shaders/Triangle.vs.hlsl
    Shaders/Triangle.ps.hlsl
    Shaders/Constants.vs.hlsl
    Shaders/Constants.ps.hlsl
    Shaders/FullScreen.vs.hlsl
    Shaders/Bright.ps.hlsl
    Shaders/Members.ps.hlsl
    Shaders/Normals.vs.hlsl
    Shaders/Normals.ps.hlsl
    Shaders/Textured.ps.hlsl
    Shaders/Tint.ps.hlsl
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

# Whether the shaders are compiled for Vulkan too: ShaderTests.cpp then checks their files.
if(LATTICE_DXC_SPIRV)
    target_compile_definitions(lattice_tests PRIVATE LATTICE_HAS_VULKAN_SHADERS)
endif()

# The Vulkan backend, only built with the Vulkan SDK (ADR-0027).
if(TARGET Lattice::VulkanRHI)
    target_sources(lattice_tests PRIVATE
        VulkanRHI/BufferTests.cpp
        VulkanRHI/CommandListTests.cpp
        VulkanRHI/ConstantAllocatorTests.cpp
        VulkanRHI/DescriptorPoolsTests.cpp
        VulkanRHI/DeviceTests.cpp
        VulkanRHI/DrawTests.cpp
        VulkanRHI/FunctionsTests.cpp
        VulkanRHI/InstanceTests.cpp
        VulkanRHI/LogicalDeviceTests.cpp
        VulkanRHI/MemoryAllocatorTests.cpp
        VulkanRHI/PhysicalDeviceTests.cpp
        VulkanRHI/PipelineLayoutTests.cpp
        VulkanRHI/PipelineTests.cpp
        VulkanRHI/QueueTests.cpp
        VulkanRHI/SamplerTests.cpp
        VulkanRHI/SurfaceTests.cpp
        VulkanRHI/SwapChainTests.cpp
        VulkanRHI/TextureTests.cpp
        VulkanRHI/UploaderTests.cpp
        VulkanRHI/WindowSwapChainTests.cpp
    )
    target_link_libraries(lattice_tests PRIVATE Lattice::VulkanRHI)
    # CreateDeviceTests.cpp then expects a Vulkan device.
    target_compile_definitions(lattice_tests PRIVATE LATTICE_HAS_VULKAN_RHI)
endif()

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

# A DLL that DynamicLibraryTests.cpp loads. It does not use the engine.
add_library(lattice_sample_library MODULE Platform/SampleLibrary.cpp)
target_link_libraries(lattice_sample_library PRIVATE lattice_warnings)
set_target_properties(lattice_sample_library PROPERTIES FOLDER Tests)
add_dependencies(lattice_tests lattice_sample_library)
target_compile_definitions(lattice_tests PRIVATE LATTICE_SAMPLE_LIBRARY="$<TARGET_FILE:lattice_sample_library>")

include(GoogleTest)
gtest_discover_tests(lattice_tests)

if(TARGET lattice_dll)
    add_subdirectory(Dll)
endif()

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

# The .shader files of Vulkan, and the SPIR-V the tool refuses (ADR-0027, section 6).
if(LATTICE_DXC AND LATTICE_DXC_SPIRV)
    add_test(NAME ShaderTool.ChecksTheSpirv
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DDXC_SPIRV=${LATTICE_DXC_SPIRV}
                -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SpirvTool/$<CONFIG>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/ShaderTool/SpirvShaders.cmake)
endif()

# What lattice_asset_tool refuses, what it says, and the files it leaves (ADR-0026, section 2).
add_test(NAME AssetTool.StopsWhereItMust
    COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:lattice_asset_tool> -DMODELS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Motifs
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/AssetTool/$<CONFIG>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/AssetTool/RefusedModels.cmake)

# What lattice_scene_tool prints, and what it says of a file it cannot read (ADR-0029, section 5).
add_test(NAME SceneTool.PrintsAScene
    COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:lattice_scene_tool> -DSCENE=${CMAKE_CURRENT_SOURCE_DIR}/SceneTool/Lamp.lscene
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SceneTool/$<CONFIG>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/SceneTool/PrintScene.cmake)
