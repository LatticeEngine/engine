cmake_minimum_required(VERSION 3.21)     # CMakePresets.json

project(Lattice
    VERSION 0.1.0
    LANGUAGES C CXX     # C: libraries of lattice_asset_tool
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# What people look for, apart from the files of CMake. With the presets:
#   build/bin/Debug, build/bin/Release   the programs, their DLLs and the files that they read; tools/ for those of the build, tests/ for the tests
#   build/package                        the zips
#   build/cmake                          the rest: nothing to look for there, except Lattice.sln
set(LATTICE_OUTPUT_DIR ${PROJECT_BINARY_DIR} CACHE PATH "Where bin/ and package/ are")
set(LATTICE_BIN_DIR ${LATTICE_OUTPUT_DIR}/bin/$<CONFIG>)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${LATTICE_BIN_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${LATTICE_BIN_DIR})

option(LATTICE_BUILD_TESTS "Build Lattice unit tests" ON)
option(LATTICE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(LATTICE_REQUIRE_VULKAN "Stop if the Vulkan SDK is not found, instead of leaving Vulkan out" OFF)
option(LATTICE_BUILD_DOCUMENTATION "Build the documentation (requires Doxygen and Graphviz)" OFF)

# Visual Studio builds the files of one project one by one unless /MP is given: one compiler process
# per core, GoogleTest included. Ninja already runs one process per file and does not need it.
if(MSVC AND CMAKE_GENERATOR MATCHES "Visual Studio")
    add_compile_options(/MP)
endif()

# Shared compiler warnings, applied to every Lattice target.
add_library(lattice_warnings INTERFACE)
if(MSVC)
    target_compile_options(lattice_warnings INTERFACE /W4 /permissive- /utf-8)
    if(LATTICE_WARNINGS_AS_ERRORS)
        target_compile_options(lattice_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(lattice_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
    if(LATTICE_WARNINGS_AS_ERRORS)
        target_compile_options(lattice_warnings INTERFACE -Werror)
    endif()
endif()

# Every engine module is declared with lattice_add_module() (ADR-0014).
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/LatticeModule.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/LatticeGame.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/LatticeTests.cmake)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

add_subdirectory(src)

if(LATTICE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# The package of the sandbox (ADR-0028), once it is built in Release:
#   cpack --config build/cmake/CPackConfig.cmake -C Release -B build/package
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_FILE_NAME "Lattice-${PROJECT_VERSION}-windows-x64")
include(CPack)

if(LATTICE_BUILD_DOCUMENTATION)
    # "dot" is the Graphviz program that draws the diagrams.
    find_package(Doxygen REQUIRED COMPONENTS dot)

    # The public API is the Public/include/ folder of every module (ADR-0014); the sources and the
    # sandbox are not documented (ADR-0015, section 6).
    file(GLOB LATTICE_MODULE_INCLUDE_DIRS LIST_DIRECTORIES true
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/*/Public/include
    )

    set(DOXYGEN_UML_LOOK YES)
    # The first sentence of a /// comment is its summary (ADR-0015, section 2).
    set(DOXYGEN_JAVADOC_AUTOBRIEF YES)
    # Pages show the include line the code writes ("Platform/Input.h"), files are listed by module.
    set(DOXYGEN_STRIP_FROM_INC_PATH ${LATTICE_MODULE_INCLUDE_DIRS})
    set(DOXYGEN_STRIP_FROM_PATH ${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime)
    # Private members are not API.
    set(DOXYGEN_EXTRACT_PRIVATE NO)
    # Every header is converted to /// (ADR-0015, section 7): only what is documented appears,
    # and a public symbol without a comment is a warning.
    set(DOXYGEN_EXTRACT_ALL NO)
    set(DOXYGEN_WARN_IF_UNDOCUMENTED YES)
    set(DOXYGEN_WARN_NO_PARAMDOC NO)
    # std::formatter specialisations: lets Doxygen know the std scope.
    set(DOXYGEN_BUILTIN_STL_SUPPORT YES)
    # detail namespaces are implementation, not API.
    set(DOXYGEN_EXCLUDE_SYMBOLS "detail" "lattice::*::detail")
    set(DOXYGEN_USE_MDFILE_AS_MAINPAGE ${CMAKE_CURRENT_SOURCE_DIR}/README.md)
    # Our theme (ADR-0006): doxygen/lattice.css, always dark. AUTO_DARK because only the AUTO_*
    # styles read their colours from CSS variables, which lattice.css overrides; LIGHT and DARK
    # write the colours in the rules themselves.
    set(DOXYGEN_HTML_COLORSTYLE AUTO_DARK)
    set(DOXYGEN_HTML_EXTRA_STYLESHEET ${CMAKE_CURRENT_SOURCE_DIR}/doxygen/lattice.css)
    # Diagrams in SVG with a transparent background, so that they sit on the dark page.
    set(DOXYGEN_DOT_IMAGE_FORMAT svg)
    set(DOXYGEN_DOT_TRANSPARENT YES)

    doxygen_add_docs(lattice_docs
        ${CMAKE_CURRENT_SOURCE_DIR}/README.md
        ${LATTICE_MODULE_INCLUDE_DIRS}
        COMMENT "Generating documentation"
    )
endif()
