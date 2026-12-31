get_property(editorSources GLOBAL PROPERTY LATTICE_EDITOR_SOURCES)

# The engine as a DLL (ADR-0029, section 9). Not with the other sections, which have the modules inside.
add_library(lattice_test_game SHARED TestGame.cpp TestGame.h)
target_compile_definitions(lattice_test_game PRIVATE TEST_GAME_BUILD)
target_link_libraries(lattice_test_game PRIVATE Lattice::Dll lattice_warnings)

# The same game before and after its code was changed: GameLibraryTests.cpp loads one, then the other. The third one says that it was
# compiled with another engine.
foreach(version 1 2 3)
    add_library(lattice_reloaded_game_${version} MODULE ReloadedGame.cpp)
    target_compile_definitions(lattice_reloaded_game_${version} PRIVATE GAME_VERSION=${version})
    target_link_libraries(lattice_reloaded_game_${version} PRIVATE Lattice::Dll lattice_warnings)
    set_target_properties(lattice_reloaded_game_${version} PROPERTIES FOLDER Tests)
endforeach()

add_executable(lattice_dll_tests
    DllTests.cpp
    EditorGameTests.cpp
    GameLibraryTests.cpp
    LiveComponentTests.cpp
    ${PROJECT_SOURCE_DIR}/src/Sandbox/LiveComponent.cpp
    ${editorSources}
)
target_include_directories(lattice_dll_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/Sandbox ${PROJECT_SOURCE_DIR}/src/Editor)
# lattice_test_files: the shaders and the font of the editor.
add_dependencies(lattice_dll_tests lattice_test_files lattice_reloaded_game_1 lattice_reloaded_game_2 lattice_reloaded_game_3 lattice_sample_library lattice_sandbox_game)
target_compile_definitions(lattice_dll_tests PRIVATE
    GAME_1="$<TARGET_FILE:lattice_reloaded_game_1>"
    GAME_2="$<TARGET_FILE:lattice_reloaded_game_2>"
    GAME_OF_ANOTHER_ENGINE="$<TARGET_FILE:lattice_reloaded_game_3>"
    SANDBOX_GAME="$<TARGET_FILE:lattice_sandbox_game>"
    NOT_A_GAME="$<TARGET_FILE:lattice_sample_library>"
)
target_link_libraries(lattice_dll_tests PRIVATE Lattice::Dll lattice_test_game GTest::gtest_main lattice_warnings)

# Windows looks for a DLL in the folder of the program.
add_custom_command(TARGET lattice_dll_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lattice_dll> $<TARGET_FILE_DIR:lattice_dll_tests>
    COMMAND_EXPAND_LISTS
    VERBATIM
)
set_target_properties(lattice_test_game lattice_dll_tests PROPERTIES FOLDER Tests)

add_dependencies(lattice_tests lattice_dll_tests)
gtest_discover_tests(lattice_dll_tests TEST_PREFIX "Dll." PROPERTIES LABELS Dll)
