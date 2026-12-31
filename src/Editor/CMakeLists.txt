# lattice_editor: the editor (ADR-0029, section 8). It uses Lattice.dll, as the DLL of a game will (section 9).
set(editorSources
    CommandRunner.cpp
    CommandRunner.h
    EditorApp.cpp
    EditorApp.h
    EditorCamera.cpp
    EditorCamera.h
    EditorSettings.cpp
    EditorSettings.h
    EditorStyle.h
    FilesPanel.cpp
    FilesPanel.h
    Handles.cpp
    Handles.h
    Hierarchy.cpp
    Hierarchy.h
    Inspector.cpp
    Inspector.h
    MaterialPanel.cpp
    MaterialPanel.h
    MaterialPreview.cpp
    MaterialPreview.h
    PerformancePanel.cpp
    PerformancePanel.h
    SceneEditor.cpp
    SceneEditor.h
    Tabs.cpp
    Tabs.h
    Viewport.cpp
    Viewport.h
    ViewportView.cpp
    ViewportView.h
)
# The tests compile them too.
list(TRANSFORM editorSources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
set_property(GLOBAL PROPERTY LATTICE_EDITOR_SOURCES ${editorSources})

if(NOT TARGET lattice_dll)
    return()
endif()

add_executable(lattice_editor main.cpp ${editorSources})

# What the Build button runs. MSBuild must not leave programs behind it: they would keep files open.
set(buildOptions "")
if(CMAKE_GENERATOR MATCHES "Visual Studio")
    set(buildOptions "\"/nodeReuse:false\"")
endif()
target_compile_definitions(lattice_editor PRIVATE
    LATTICE_EDITOR_PROJECT="${PROJECT_SOURCE_DIR}/src/Sandbox/Sandbox.lattice"
    LATTICE_EDITOR_CMAKE="${CMAKE_COMMAND}"
    LATTICE_EDITOR_BUILD_FOLDER="${PROJECT_BINARY_DIR}"
    LATTICE_EDITOR_CONFIGURATION="$<CONFIG>"
    LATTICE_EDITOR_BUILD_OPTIONS=${buildOptions}
)
target_link_libraries(lattice_editor PRIVATE Lattice::Dll lattice_warnings)
set_target_properties(lattice_editor PROPERTIES FOLDER Editor)

# Next to the sandbox, whose shaders/, assets/, fonts/, Lattice.dll and lattice_sandbox_game.dll it uses.
set_target_properties(lattice_editor PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:lattice_app>")
add_dependencies(lattice_editor lattice_app_live)
