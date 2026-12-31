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
