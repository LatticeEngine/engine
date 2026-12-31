# lattice_add_game(<target>
#     PROJECT   <file.lattice>
#     NAME      <name of the program>     the target if it is missing
#     SOURCES   <.cpp and .h files>       one of them has LATTICE_GAME: see Engine/Game.h
#     ASSETS    <images, .lscene, .lmaterial>
#     MODELS    <.gltf, .glb, .fbx, .obj>
#     SURFACES  <.surface.hlsl files>
#     FILES     <file> ...                put in the package as they are: a README, licenses
#     ASSETS_OF <target>                  another program already makes shaders/ and assets/: none of the three lists. All the programs
#                                         are in one folder, so only one of them may make these files
# )
#
# A game in its two forms (ADR-0029, section 10), from the same files:
#
#   <target>            the program of the players, everything inside. It opens the first scene of the project.
#   <target>_game       the same code in a DLL, that the editor loads. Only where there is an editor.
#   <target>_package    the zip for the players, in <build>/package, started once to check it. Build it in Release:
#
#       cmake --build build/cmake --config Release --target <target>_package
#
# The editor looks for the DLL next to itself, and finds these names from "game = <target>" in the project file.
set(_latticeGameDir ${CMAKE_CURRENT_LIST_DIR})

function(lattice_add_game target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "PROJECT;NAME;ASSETS_OF" "SOURCES;ASSETS;MODELS;SURFACES;FILES")
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "lattice_add_game(${target}): unknown arguments ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT ARG_PROJECT OR NOT ARG_SOURCES)
        message(FATAL_ERROR "lattice_add_game(${target}): PROJECT and SOURCES are needed")
    endif()
    if(NOT ARG_NAME)
        set(ARG_NAME ${target})
    endif()
    get_filename_component(project ${ARG_PROJECT} ABSOLUTE)
    get_filename_component(projectName ${project} NAME)

    # The first scene, for the package. CMake runs again when the project changes.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${project})
    file(STRINGS ${project} lines ENCODING UTF-8 REGEX "^[ \t]*(scene|game)[ \t]*=")
    set(scene "")
    foreach(line IN LISTS lines)
        string(REGEX MATCH "^[ \t]*(scene|game)[ \t]*=[ \t]*(.*)$" matched "${line}")
        set(key ${CMAKE_MATCH_1})
        string(STRIP "${CMAKE_MATCH_2}" ${key})
    endforeach()
    if(NOT "${game}" STREQUAL "${target}")
        message(FATAL_ERROR "lattice_add_game(${target}): ${projectName} must have the line \"game = ${target}\"")
    endif()

    # ---- For the players ------------------------------------------------------------------------
    add_executable(${target} ${_latticeGameDir}/../src/Launch/main.cpp ${ARG_SOURCES})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${target} PRIVATE LATTICE_GAME_PROGRAM LATTICE_GAME_PROJECT="${projectName}" LATTICE_GAME_NAME="${ARG_NAME}")
    target_link_libraries(${target} PRIVATE Lattice::Engine lattice_warnings)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${ARG_NAME} FOLDER Games)
    if(MSVC)
        # No console behind the window. main() stays the entry.
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE ON)
        target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${project} $<TARGET_FILE_DIR:${target}>
        VERBATIM
    )
    if(ARG_ASSETS_OF)
        add_dependencies(${target} ${ARG_ASSETS_OF})
    else()
        lattice_add_surfaces(${target} FILES ${ARG_SURFACES})
        if(ARG_ASSETS)
            lattice_add_assets(${target} FILES ${ARG_ASSETS})
        endif()
        if(ARG_MODELS)
            lattice_add_motifs(${target} FILES ${ARG_MODELS})
        endif()
    endif()

    # ---- For the editor -------------------------------------------------------------------------
    if(TARGET lattice_dll)
        add_library(${target}_game MODULE ${ARG_SOURCES})
        target_include_directories(${target}_game PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(${target}_game PRIVATE Lattice::Dll lattice_warnings)
        set_target_properties(${target}_game PROPERTIES FOLDER Games)
    endif()

    # ---- The package ----------------------------------------------------------------------------
    if(NOT scene)
        return()    # nothing to open
    endif()
    # Out of the package of the engine, which installs everything that has no component of its own.
    set(component COMPONENT ${target} EXCLUDE_FROM_ALL)
    install(TARGETS ${target} RUNTIME DESTINATION . ${component})
    install(FILES ${project} DESTINATION . ${component})
    install(DIRECTORY "$<TARGET_FILE_DIR:${target}>/shaders" "$<TARGET_FILE_DIR:${target}>/fonts" DESTINATION . ${component})
    # Only what its scenes use.
    install(CODE "
        set(tool \"$<TARGET_FILE:lattice_scene_tool>\")
        set(assets \"$<TARGET_FILE_DIR:${target}>/assets\")
        set(scene \"${scene}\")
        include(\"${_latticeGameDir}/InstallGameAssets.cmake\")
    " ${component})
    add_dependencies(${target} lattice_scene_tool)
    if(ARG_FILES)
        install(FILES ${ARG_FILES} DESTINATION . ${component})
    endif()
    set(root ${_latticeGameDir}/..)
    install(FILES ${root}/LICENSE DESTINATION licenses RENAME Lattice.txt ${component})
    install(FILES ${root}/third_party/stb/LICENSE DESTINATION licenses RENAME stb.txt ${component})
    install(FILES ${root}/third_party/roboto/LICENSE DESTINATION licenses RENAME Roboto.txt ${component})
    if(MSVC)
        # The DLLs of the C++ runtime, for the machines without Visual C++.
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP ON)
        include(InstallRequiredSystemLibraries)
        install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION . ${component})
    endif()

    set(packageName "${ARG_NAME}-windows-x64")
    set(packageConfig ${PROJECT_BINARY_DIR}/CPackGame-${target}.cmake)
    file(CONFIGURE OUTPUT ${packageConfig} CONTENT
"# Written by lattice_add_game(${target}).
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME \"${ARG_NAME}\")
set(CPACK_PACKAGE_VENDOR \"${ARG_NAME}\")
set(CPACK_PACKAGE_DESCRIPTION \"${ARG_NAME}\")
set(CPACK_PACKAGE_VERSION \"${PROJECT_VERSION}\")
set(CPACK_PACKAGE_FILE_NAME \"${packageName}\")
set(CPACK_CMAKE_GENERATOR \"${CMAKE_GENERATOR}\")
set(CPACK_INSTALL_CMAKE_PROJECTS \"${PROJECT_BINARY_DIR};${ARG_NAME};${target};/\")
" @ONLY)
    add_custom_target(${target}_package
        COMMAND ${CMAKE_CPACK_COMMAND} --config ${packageConfig} -C $<CONFIG> -B ${PROJECT_BINARY_DIR}/cpack
        COMMAND ${CMAKE_COMMAND} -DPACKAGE=${PROJECT_BINARY_DIR}/cpack/${packageName}.zip -DPROGRAM=${ARG_NAME}.exe
                -DWORK_DIR=${PROJECT_BINARY_DIR}/cpack/check-${target} -P ${_latticeGameDir}/CheckGame.cmake
        # Only once it works.
        COMMAND ${CMAKE_COMMAND} -E make_directory ${LATTICE_OUTPUT_DIR}/package
        COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_BINARY_DIR}/cpack/${packageName}.zip ${LATTICE_OUTPUT_DIR}/package
        COMMAND ${CMAKE_COMMAND} -E echo "The package is ready: ${LATTICE_OUTPUT_DIR}/package/${packageName}.zip"
        COMMENT "Making the package of ${ARG_NAME}"
        VERBATIM
    )
    add_dependencies(${target}_package ${target})
    set_target_properties(${target}_package PROPERTIES FOLDER Games)
endfunction()
