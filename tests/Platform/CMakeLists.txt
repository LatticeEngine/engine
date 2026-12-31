lattice_add_tests(Platform DEVICE
    LIBRARIES Lattice::Platform
    FILES
        ClipboardTests.cpp
        DynamicLibraryTests.cpp
        EventTests.cpp
        ExecutableDirectoryTests.cpp
        InputTests.cpp
        ProcessTests.cpp
        UserDataDirectoryTests.cpp
        Win32InputTests.cpp
        WindowTests.cpp
)
# A DLL that DynamicLibraryTests.cpp loads. It does not use the engine.
add_library(lattice_sample_library MODULE SampleLibrary.cpp)
target_link_libraries(lattice_sample_library PRIVATE lattice_warnings)
set_target_properties(lattice_sample_library PROPERTIES FOLDER Tests)
add_dependencies(lattice_platform_tests lattice_sample_library)
target_compile_definitions(lattice_platform_tests PRIVATE LATTICE_CMAKE="${CMAKE_COMMAND}" LATTICE_SAMPLE_LIBRARY="$<TARGET_FILE:lattice_sample_library>")
