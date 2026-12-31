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

# What lattice_asset_tool refuses, what it says, and the files it leaves (ADR-0026, section 2).
add_test(NAME AssetTool.StopsWhereItMust
    COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:lattice_asset_tool> -DMODELS_DIR=${PROJECT_SOURCE_DIR}/tests/Motifs
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/AssetTool/$<CONFIG>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/RefusedModels.cmake)
set_tests_properties(AssetTool.StopsWhereItMust PROPERTIES LABELS Tools)
