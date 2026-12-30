# lattice_asset_tool: turns a model made by an artist into a .lmotif file (ADR-0026, sections 2 and 3).
# lattice_add_motifs runs it during the build.

add_subdirectory(Libraries)

# Everything but main(), so that lattice_tests can call it.
add_library(lattice_asset_tool_core STATIC
    FbxReader.cpp
    GltfReader.cpp
    ImageCompression.cpp
    ImagePreparation.cpp
    MaterialConverter.cpp
    ModelConverter.cpp
    FbxReader.h
    GltfReader.h
    ImageCompression.h
    ImagePreparation.h
    MaterialConverter.h
    ModelConverter.h
    SourceModel.h
)
target_include_directories(lattice_asset_tool_core PUBLIC ${PROJECT_SOURCE_DIR}/src/Programs)
target_link_libraries(lattice_asset_tool_core
    PUBLIC Lattice::Asset Lattice::Image Lattice::RHI
    PRIVATE lattice_asset_tool_libraries lattice_warnings
)

add_executable(lattice_asset_tool main.cpp)
target_link_libraries(lattice_asset_tool PRIVATE lattice_asset_tool_core lattice_warnings)

set_target_properties(lattice_asset_tool lattice_asset_tool_core PROPERTIES FOLDER Programs)
