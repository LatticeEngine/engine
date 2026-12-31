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
