# lattice_add_module(<Name>
#     SOURCES      <.cpp files>
#     HEADERS      <.h files, listed only so they show up in the IDE>
#     PUBLIC_DEPS  <Lattice::X ...>   modules this module's headers include
#     PRIVATE_DEPS <Lattice::X ...>   modules only its sources include
#     PUBLIC_DEFINITIONS <NAME ...>   preprocessor definitions for the module and its users
# )
#
# Declares the static library lattice_<name> and its alias Lattice::<Name> (ADR-0014). Called from
# the module's folder (ADR-0014 and its amendment on Public/Private):
#   Public/include/    the API: include directory of the module and of every module linking to it
#   Private/include/   headers only the module's sources see (optional folder)
#   Private/source/    the .cpp files
#
# A module without SOURCES (only headers, such as RHI before its first .cpp) is an INTERFACE
# library: same name, same include directory, same dependencies, nothing compiled. It may not have
# PRIVATE_DEPS, since nothing of its own is compiled.
function(lattice_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;HEADERS;PUBLIC_DEPS;PRIVATE_DEPS;PUBLIC_DEFINITIONS")

    string(TOLOWER ${name} lowerName)
    set(target lattice_${lowerName})

    if(NOT ARG_SOURCES)
        if(ARG_PRIVATE_DEPS)
            message(FATAL_ERROR "lattice_add_module(${name}): a module without sources cannot have PRIVATE_DEPS")
        endif()
        add_library(${target} INTERFACE ${ARG_HEADERS})
        add_library(Lattice::${name} ALIAS ${target})
        target_include_directories(${target} INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Public/include)
        target_compile_features(${target} INTERFACE cxx_std_20)
        target_compile_definitions(${target} INTERFACE ${ARG_PUBLIC_DEFINITIONS})
        target_link_libraries(${target} INTERFACE ${ARG_PUBLIC_DEPS})
        set_target_properties(${target} PROPERTIES FOLDER Runtime)
        return()
    endif()

    add_library(${target} STATIC ${ARG_SOURCES} ${ARG_HEADERS})
    add_library(Lattice::${name} ALIAS ${target})

    target_include_directories(${target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Public/include)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/Private/include)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Private/include)
    endif()
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_compile_definitions(${target} PUBLIC ${ARG_PUBLIC_DEFINITIONS})
    target_link_libraries(${target}
        PUBLIC ${ARG_PUBLIC_DEPS}
        PRIVATE ${ARG_PRIVATE_DEPS} lattice_warnings
    )
    # Grouped under "Runtime" in Visual Studio's solution explorer.
    set_target_properties(${target} PROPERTIES FOLDER Runtime)
endfunction()
