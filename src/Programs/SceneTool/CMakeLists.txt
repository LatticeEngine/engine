# lattice_scene_tool: shows a .lscene file as text, for a person or for Git (ADR-0029, section 5).

# Everything but main(), so that the tests can call it.
add_library(lattice_scene_tool_core STATIC
    SceneAssets.cpp
    SceneAssets.h
    SceneText.cpp
    SceneText.h
)
target_include_directories(lattice_scene_tool_core PUBLIC ${PROJECT_SOURCE_DIR}/src/Programs)
target_link_libraries(lattice_scene_tool_core
    PUBLIC Lattice::Asset
    PRIVATE lattice_warnings
)

add_executable(lattice_scene_tool main.cpp)
target_link_libraries(lattice_scene_tool PRIVATE lattice_scene_tool_core lattice_warnings)

set_target_properties(lattice_scene_tool lattice_scene_tool_core PROPERTIES FOLDER Programs)
