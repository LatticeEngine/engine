# Apart from the programs that people start, with their own shaders/, assets/ and fonts/.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${LATTICE_BIN_DIR}/tests)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${LATTICE_BIN_DIR}/tests)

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
set_target_properties(gtest gtest_main PROPERTIES FOLDER ThirdParty)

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

# All the sections: cmake --build --preset tests
add_custom_target(lattice_tests)
set_target_properties(lattice_tests PROPERTIES FOLDER Tests)

include(GoogleTest)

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

# ---- The sections --------------------------------------------------------------------------------

# One folder each, with its own CMakeLists.txt: see cmake/LatticeTests.cmake.
add_subdirectory(Core)
add_subdirectory(IO)
add_subdirectory(Logging)
add_subdirectory(Memory)
add_subdirectory(Text)
add_subdirectory(Math)
add_subdirectory(Geometry)
add_subdirectory(Image)
add_subdirectory(Platform)
add_subdirectory(Scene)
add_subdirectory(RHI)
add_subdirectory(D3D12RHI)
if(TARGET Lattice::VulkanRHI)
    add_subdirectory(VulkanRHI)
endif()
add_subdirectory(Renderer)
add_subdirectory(UI)
add_subdirectory(Asset)
add_subdirectory(Engine)
add_subdirectory(Sandbox)
add_subdirectory(Editor)
add_subdirectory(AssetTool)
add_subdirectory(SceneTool)
add_subdirectory(ShaderTool)
if(TARGET lattice_dll)
    add_subdirectory(Dll)
endif()
