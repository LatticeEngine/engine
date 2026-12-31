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
