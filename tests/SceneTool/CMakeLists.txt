lattice_add_tests(SceneTool
    LIBRARIES lattice_scene_tool_core
    FILES
        SceneAssetsTests.cpp
        SceneTextTests.cpp
)

# What lattice_scene_tool prints, and what it says of a file it cannot read (ADR-0029, section 5).
add_test(NAME SceneTool.PrintsAScene
    COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:lattice_scene_tool> -DSCENE=${CMAKE_CURRENT_SOURCE_DIR}/Lamp.lscene
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SceneTool/$<CONFIG>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/PrintScene.cmake)
set_tests_properties(SceneTool.PrintsAScene PROPERTIES LABELS Tools)
