# lattice_editor: the editor (ADR-0029, section 8). It uses Lattice.dll, as the DLL of a game will (section 9).
if(NOT TARGET lattice_dll)
    return()
endif()

add_executable(lattice_editor
    main.cpp
    EditorApp.cpp
    EditorApp.h
    EditorCamera.cpp
    EditorCamera.h
    Viewport.cpp
    Viewport.h
)
target_link_libraries(lattice_editor PRIVATE Lattice::Dll lattice_warnings)
set_target_properties(lattice_editor PROPERTIES FOLDER Editor)

# Next to the sandbox, whose shaders/, assets/, fonts/ and Lattice.dll it uses: the scene that it opens has a surface of the sandbox.
# Until a project says where its files are (section 10).
set_target_properties(lattice_editor PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:lattice_app>")
add_dependencies(lattice_editor lattice_app_live)
