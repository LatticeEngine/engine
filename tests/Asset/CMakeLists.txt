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
