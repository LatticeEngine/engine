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

# ---- What the sections share ---------------------------------------------------------------------

# The files next to the programs: shaders/, assets/ and fonts/. All the sections are in the same folder.
add_custom_target(lattice_test_files)
set_target_properties(lattice_test_files PROPERTIES FOLDER Tests)

# What the tests shared by the backends need (ADR-0027, section 4).
add_library(lattice_test_support STATIC Support/DeviceTest.cpp Support/DeviceTest.h Support/PrivateClipboard.h)
# "Support/DeviceTest.h", from every folder of tests.
target_include_directories(lattice_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lattice_test_support PUBLIC Lattice::RHI Lattice::D3D12RHI Lattice::Platform GTest::gtest PRIVATE lattice_warnings)
if(TARGET Lattice::VulkanRHI)
    # The Vulkan backend, only built with the Vulkan SDK (ADR-0027). CreateDeviceTests.cpp then expects a Vulkan device.
    target_link_libraries(lattice_test_support PUBLIC Lattice::VulkanRHI)
    target_compile_definitions(lattice_test_support PUBLIC LATTICE_HAS_VULKAN_RHI)
endif()
set_target_properties(lattice_test_support PROPERTIES FOLDER Tests)

# All the sections: cmake --build build --config Debug --target lattice_tests
add_custom_target(lattice_tests)
set_target_properties(lattice_tests PROPERTIES FOLDER Tests)

include(GoogleTest)

# lattice_add_tests(<Section>
#     FILES     <Name>Tests.cpp ...   in the folder <Section>
#     LIBRARIES <module> ...          what this section tests
#     DEVICE                          optional: it opens a window or a graphics card, and reads the shaders and the assets
# )
#
# One program per folder of tests, lattice_<section>_tests: what breaks has a name, a crash only stops its own section, and
# a change only links the programs that it touches. With CTest, the section is a label, and comes before the name of the test:
#
#     ctest --test-dir build -C Debug -L "^Math$"
#
# RunTests.ps1 runs them all at once, and shows a table.
function(lattice_add_tests section)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "DEVICE" "" "FILES;LIBRARIES")
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "lattice_add_tests(${section}): unknown arguments ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    string(TOLOWER ${section} name)
    set(target lattice_${name}_tests)
    list(TRANSFORM ARG_FILES PREPEND ${section}/)
    add_executable(${target} ${ARG_FILES})
    target_link_libraries(${target} PRIVATE ${ARG_LIBRARIES} GTest::gtest_main lattice_warnings)
    if(ARG_DEVICE)
        target_link_libraries(${target} PRIVATE lattice_test_support)
        add_dependencies(${target} lattice_test_files)
    endif()
    set_target_properties(${target} PROPERTIES FOLDER Tests)
    add_dependencies(lattice_tests ${target})
    gtest_discover_tests(${target} TEST_PREFIX "${section}." PROPERTIES LABELS ${section})
endfunction()

# ---- The sections --------------------------------------------------------------------------------

lattice_add_tests(Core
    LIBRARIES Lattice::Core
    FILES
        ClockTests.cpp
        FixedStepperTests.cpp
        TimeTests.cpp
)

lattice_add_tests(IO
    LIBRARIES Lattice::Core
    FILES
        ByteTests.cpp
        FileTests.cpp
)

lattice_add_tests(Logging
    LIBRARIES Lattice::Core
    FILES
        FileSinkTests.cpp
        LogFileTests.cpp
        LogHistoryTests.cpp
        LoggerTests.cpp
)

lattice_add_tests(Memory
    LIBRARIES Lattice::Core
    FILES
        RangeAllocatorTests.cpp
)

lattice_add_tests(Text
    LIBRARIES Lattice::Core
    FILES
        Utf8Tests.cpp
)

lattice_add_tests(Math
    LIBRARIES Lattice::Core
    FILES
        ColorTests.cpp
        MathsGeneralTests.cpp
        MatrixTests.cpp
        QuaternionTests.cpp
        VectorTests.cpp
)

lattice_add_tests(Geometry
    LIBRARIES Lattice::Geometry
    FILES
        AABBTests.cpp
        CapsuleTests.cpp
        ClosestPointTests.cpp
        DynamicBVHBalanceTests.cpp
        DynamicBVHFrustumTests.cpp
        DynamicBVHQueryTests.cpp
        DynamicBVHRaycastTests.cpp
        DynamicBVHTests.cpp
        FrustumTests.cpp
        OBBTests.cpp
        OverlapTests.cpp
        PlaneTests.cpp
        QuadTests.cpp
        RayTests.cpp
        RaycastTests.cpp
        SegmentTests.cpp
        SphereTests.cpp
        TriangleTests.cpp
)

lattice_add_tests(Image
    LIBRARIES Lattice::Image
    FILES
        LoadImageTests.cpp
        MipmapTests.cpp
)

lattice_add_tests(Platform DEVICE
    LIBRARIES Lattice::Platform
    FILES
        ClipboardTests.cpp
        DynamicLibraryTests.cpp
        EventTests.cpp
        ExecutableDirectoryTests.cpp
        InputTests.cpp
        ProcessTests.cpp
        UserDataDirectoryTests.cpp
        Win32InputTests.cpp
        WindowTests.cpp
)
# A DLL that DynamicLibraryTests.cpp loads. It does not use the engine.
add_library(lattice_sample_library MODULE Platform/SampleLibrary.cpp)
target_link_libraries(lattice_sample_library PRIVATE lattice_warnings)
set_target_properties(lattice_sample_library PROPERTIES FOLDER Tests)
add_dependencies(lattice_platform_tests lattice_sample_library)
target_compile_definitions(lattice_platform_tests PRIVATE LATTICE_CMAKE="${CMAKE_COMMAND}" LATTICE_SAMPLE_LIBRARY="$<TARGET_FILE:lattice_sample_library>")

lattice_add_tests(Scene
    LIBRARIES Lattice::Scene
    FILES
        ComponentTests.cpp
        ComponentTypesTests.cpp
        FieldsTests.cpp
        InterpolationTests.cpp
        SceneTests.cpp
        SystemTests.cpp
        TransformTests.cpp
        UpdateTests.cpp
)

lattice_add_tests(RHI DEVICE
    LIBRARIES lattice_asset_tool_core Lattice::RHI
    FILES
        BackendTests.cpp
        BlendTests.cpp
        BufferStatesTests.cpp
        ConstantsTests.cpp
        CreateDeviceTests.cpp
        DepthReadTests.cpp
        DepthTests.cpp
        DispatchTests.cpp
        DrawTests.cpp
        FormatTests.cpp
        FrameTests.cpp
        IndexBufferTests.cpp
        InstanceTests.cpp
        PoolTests.cpp
        QueueTests.cpp
        ReadbackTests.cpp
        RenderTargetTests.cpp
        SampledTextureTests.cpp
        ShaderFileTests.cpp
        ShaderTests.cpp
        ShaderUsesTests.cpp
        StorageBufferTests.cpp
        StorageTextureTests.cpp
        TextureBindingTests.cpp
        TextureDescTests.cpp
)
# Whether the shaders are compiled for Vulkan too: ShaderTests.cpp then checks their files.
if(LATTICE_DXC_SPIRV)
    target_compile_definitions(lattice_rhi_tests PRIVATE LATTICE_HAS_VULKAN_SHADERS)
endif()

lattice_add_tests(D3D12RHI DEVICE
    LIBRARIES Lattice::D3D12RHI
    FILES
        BufferTests.cpp
        ComputePipelineTests.cpp
        ConstantAllocatorTests.cpp
        DescriptorHeapsTests.cpp
        DeviceTests.cpp
        PipelineTests.cpp
        QueueTests.cpp
        RootSignatureTests.cpp
        SamplerTests.cpp
        SwapChainTests.cpp
        TextureTests.cpp
        TextureViewsTests.cpp
        UploadTests.cpp
)

if(TARGET Lattice::VulkanRHI)
    lattice_add_tests(VulkanRHI DEVICE
        LIBRARIES Lattice::VulkanRHI
        FILES
            BufferTests.cpp
            CommandListTests.cpp
            ConstantAllocatorTests.cpp
            DescriptorPoolsTests.cpp
            DeviceTests.cpp
            DrawTests.cpp
            FunctionsTests.cpp
            InstanceTests.cpp
            LogicalDeviceTests.cpp
            MemoryAllocatorTests.cpp
            PhysicalDeviceTests.cpp
            PipelineLayoutTests.cpp
            PipelineTests.cpp
            QueueTests.cpp
            SamplerTests.cpp
            SurfaceTests.cpp
            SwapChainTests.cpp
            TextureTests.cpp
            UploaderTests.cpp
            WindowSwapChainTests.cpp
    )
endif()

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

lattice_add_tests(UI DEVICE
    LIBRARIES Lattice::UI
    FILES
        ButtonTests.cpp
        DrawListTests.cpp
        DrawTextTests.cpp
        EditingWidgetsTests.cpp
        FontTests.cpp
        GlyphAtlasTests.cpp
        InterfaceTests.cpp
        LogViewTests.cpp
        PainterTests.cpp
        PanelTests.cpp
        PinnedTests.cpp
        RectTests.cpp
        RowPackerTests.cpp
        ScrollBarTests.cpp
        SplitterTests.cpp
        StackTests.cpp
        TextFieldTests.cpp
        TextTests.cpp
        TreeTests.cpp
        WidgetTests.cpp
)
target_compile_definitions(lattice_ui_tests PRIVATE LATTICE_ROBOTO="${PROJECT_SOURCE_DIR}/third_party/roboto/Roboto-Regular.ttf")

lattice_add_tests(Asset DEVICE
    LIBRARIES lattice_asset_tool_core Lattice::Engine
    FILES
        AssetManagerTests.cpp
        FieldBytesTests.cpp
        ImageTextureTests.cpp
        MaterialFileTests.cpp
        MotifFileTests.cpp
        SceneConversionTests.cpp
        SceneFileTests.cpp
)

lattice_add_tests(Engine DEVICE
    LIBRARIES Lattice::Engine
    FILES
        ApplicationDepthTests.cpp
        ApplicationSceneTests.cpp
        ApplicationTests.cpp
        ApplicationWidgetsTests.cpp
        ProjectTests.cpp
)
target_compile_definitions(lattice_engine_tests PRIVATE LATTICE_SANDBOX_ASSETS="${PROJECT_SOURCE_DIR}/src/Sandbox/Assets")

lattice_add_tests(Sandbox DEVICE
    LIBRARIES Lattice::Engine
    FILES
        DemoSceneTests.cpp
        SandboxComponentsTests.cpp
)
# The sandbox is a program: its files are compiled here too.
target_sources(lattice_sandbox_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Sandbox/DemoScene.cpp ${PROJECT_SOURCE_DIR}/src/Sandbox/SandboxComponents.cpp)
target_include_directories(lattice_sandbox_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Sandbox)
target_compile_definitions(lattice_sandbox_tests PRIVATE LATTICE_SANDBOX_ASSETS="${PROJECT_SOURCE_DIR}/src/Sandbox/Assets")

lattice_add_tests(Editor DEVICE
    LIBRARIES Lattice::Engine
    FILES
        CommandRunnerTests.cpp
        EditorAppTests.cpp
        EditorCameraTests.cpp
        EditorSettingsTests.cpp
        FilesPanelTests.cpp
        HandlesTests.cpp
        SceneEditorTests.cpp
)
# And so is the editor: its code, except main.cpp.
get_property(editorSources GLOBAL PROPERTY LATTICE_EDITOR_SOURCES)
target_sources(lattice_editor_tests PRIVATE ${editorSources})
target_include_directories(lattice_editor_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Editor)
target_compile_definitions(lattice_editor_tests PRIVATE LATTICE_CMAKE="${CMAKE_COMMAND}"
    LATTICE_ROBOTO="${PROJECT_SOURCE_DIR}/third_party/roboto/Roboto-Regular.ttf")

lattice_add_tests(AssetTool DEVICE
    LIBRARIES lattice_asset_tool_core Lattice::Renderer
    FILES
        FbxReaderTests.cpp
        GltfReaderTests.cpp
        ImageCompressionTests.cpp
        ImagePreparationTests.cpp
        MaterialConverterTests.cpp
        ModelConverterTests.cpp
        MotifsTests.cpp
)

lattice_add_tests(SceneTool
    LIBRARIES lattice_scene_tool_core
    FILES
        SceneAssetsTests.cpp
        SceneTextTests.cpp
)

lattice_add_tests(ShaderTool
    LIBRARIES lattice_shader_tool_core
    FILES
        SpirvTests.cpp
)

# ---- The files ------------------------------------------------------------------------------------

# The shaders of the loadShader tests, compiled into shaders/ next to the programs
# (ADR-0017, ADR-0018).
lattice_add_shaders(lattice_test_files FILES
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

# The surfaces of the material tests, and the ones of the engine (ADR-0021).
lattice_add_surfaces(lattice_test_files FILES
    Surfaces/Holes.surface.hlsl
    Surfaces/Values.surface.hlsl
    Surfaces/Normals.surface.hlsl
    Surfaces/Tangents.surface.hlsl
)

# The models of MotifsTests.cpp, converted as the ones of a game (ADR-0026, section 2).
lattice_add_motifs(lattice_test_files FILES
    Motifs/Car.gltf
    Motifs/Sign.fbx
    Motifs/Roof.obj
)
lattice_add_motifs(lattice_test_files FILES
    Motifs/Centimetres.gltf
    SCALE 0.01
    FLIP_GREEN
)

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

set_tests_properties(AssetTool.StopsWhereItMust SceneTool.PrintsAScene PROPERTIES LABELS Tools)
foreach(test IN ITEMS ShaderTool.RefusesWhatTheEngineCannotBind ShaderTool.RefusesWrongSurfaces ShaderTool.ChecksTheSpirv)
    if(TEST ${test})
        set_tests_properties(${test} PROPERTIES LABELS Tools)
    endif()
endforeach()
