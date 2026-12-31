# lattice_add_tests(<Section>
#     FILES     <Name>Tests.cpp ...
#     LIBRARIES <module> ...          what this section tests
#     DEVICE                          optional: it opens a window or a graphics card, and reads the shaders and the assets
# )
#
# Called by the CMakeLists.txt of a folder of tests. One program per folder, lattice_<section>_tests: what breaks has a name, a crash only stops its own section, and
# a change only links the programs that it touches. With CTest, the section is a label, and comes before the name of the test:
#
#     ctest --test-dir build/cmake -C Debug -L "^Math$"
#
# tests/RunTests.ps1 runs them all at once, and shows a table.
function(lattice_add_tests section)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "DEVICE" "" "FILES;LIBRARIES")
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "lattice_add_tests(${section}): unknown arguments ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    string(TOLOWER ${section} name)
    set(target lattice_${name}_tests)
    add_executable(${target} ${ARG_FILES})
    target_link_libraries(${target} PRIVATE ${ARG_LIBRARIES} GTest::gtest_main lattice_warnings)
    if(ARG_DEVICE)
        target_link_libraries(${target} PRIVATE lattice_test_support)
        add_dependencies(${target} lattice_test_files)
    endif()
    set_target_properties(${target} PROPERTIES FOLDER Tests)
    add_dependencies(lattice_tests ${target})
    gtest_discover_tests(${target} TEST_PREFIX "${section}." PROPERTIES LABELS ${section})
endfunction()
