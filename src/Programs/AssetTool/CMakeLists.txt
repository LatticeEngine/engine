# lattice_asset_tool: turns a model made by an artist into a .motif file (ADR-0026, sections 2 and 3).
# lattice_add_motifs runs it during the build.

# The libraries of the tool, in C and without our warnings. No other program links them: a game ships
# none of this.
add_library(lattice_asset_tool_libraries STATIC
    Cgltf.c
    ${PROJECT_SOURCE_DIR}/third_party/mikktspace/mikktspace.c
)
target_include_directories(lattice_asset_tool_libraries SYSTEM PUBLIC
    ${PROJECT_SOURCE_DIR}/third_party/cgltf
    ${PROJECT_SOURCE_DIR}/third_party/mikktspace
)
if(MSVC)
    target_compile_options(lattice_asset_tool_libraries PRIVATE /W0)
    target_compile_definitions(lattice_asset_tool_libraries PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(lattice_asset_tool_libraries PRIVATE -w)
endif()

# Everything but main(), so that lattice_tests can call it.
add_library(lattice_asset_tool_core STATIC
    GltfReader.cpp
    ModelConverter.cpp
    GltfReader.h
    ModelConverter.h
    SourceModel.h
)
target_include_directories(lattice_asset_tool_core PUBLIC ${PROJECT_SOURCE_DIR}/src/Programs)
target_link_libraries(lattice_asset_tool_core
    PUBLIC Lattice::Asset
    PRIVATE lattice_asset_tool_libraries lattice_warnings
)

add_executable(lattice_asset_tool main.cpp)
target_link_libraries(lattice_asset_tool PRIVATE lattice_asset_tool_core lattice_warnings)

set_target_properties(lattice_asset_tool lattice_asset_tool_core lattice_asset_tool_libraries PROPERTIES FOLDER Programs)
