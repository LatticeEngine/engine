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

# ---------------------------------------------------------------------------------------------------
# Shaders (ADR-0017, ADR-0018)
# ---------------------------------------------------------------------------------------------------

# DXC, the HLSL compiler: newest Windows SDK first, then the Vulkan SDK. LATTICE_DXC is a cache
# variable: set it to force another dxc.exe.
set(_latticeDxcHints "")
if(WIN32)
    set(_latticeKitsBin "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin")
    file(GLOB _latticeSdkDirs LIST_DIRECTORIES true "${_latticeKitsBin}/10.*")
    list(SORT _latticeSdkDirs COMPARE NATURAL ORDER DESCENDING)
    foreach(_dir IN LISTS _latticeSdkDirs)
        list(APPEND _latticeDxcHints "${_dir}/x64")
    endforeach()
endif()
if(DEFINED ENV{VULKAN_SDK})
    list(APPEND _latticeDxcHints "$ENV{VULKAN_SDK}/Bin")
endif()

find_program(LATTICE_DXC NAMES dxc HINTS ${_latticeDxcHints} DOC "Path to dxc.exe, the HLSL compiler")

if(LATTICE_DXC)
    message(STATUS "Lattice: HLSL compiler ${LATTICE_DXC}")
elseif(WIN32)
    message(FATAL_ERROR "Lattice: dxc.exe not found. Install the Windows SDK (or the Vulkan SDK), "
                        "or set LATTICE_DXC to the path of dxc.exe.")
else()
    message(STATUS "Lattice: dxc not found, shaders will not be compiled")
endif()

# lattice_add_shaders(<target>
#     FILES <Name>.<stage>.hlsl ...   stage: vs, ps or cs; entry point: main
# )
#
# Compiles each shader at build time into the shaders/ folder next to <target>'s executable
# (ADR-0017): DXC writes Triangle.vs.dxil in the build's shaders.dir/, then lattice_shader_tool
# reads its reflection and writes shaders/Triangle.vs.d3d12.shader (ADR-0018, section 4).
# <target> is built after its shaders, a shader that does not compile or that uses a resource the
# engine cannot bind fails the build, and editing a shader, one of the .hlsli files it includes or
# the tool rebuilds it. The shader's own folder is on the include path.
function(lattice_add_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "FILES")

    if(NOT LATTICE_DXC)
        return()
    endif()
    if(NOT ARG_FILES)
        message(FATAL_ERROR "lattice_add_shaders(${target}): no FILES")
    endif()
    if(NOT TARGET lattice_shader_tool)
        message(FATAL_ERROR "lattice_add_shaders(${target}): the lattice_shader_tool target does not exist")
    endif()

    # The tool loads dxcompiler.dll from the folder of dxc.exe.
    get_filename_component(dxcDir ${LATTICE_DXC} DIRECTORY)

    # The executable's folder, as the build lays it out: <binary dir>/<Config>/ with Visual Studio,
    # <binary dir>/ with single-configuration generators. OUTPUT cannot use $<TARGET_FILE_DIR>.
    get_target_property(binaryDir ${target} BINARY_DIR)
    get_target_property(runtimeDir ${target} RUNTIME_OUTPUT_DIRECTORY)
    if(runtimeDir)
        set(binaryDir ${runtimeDir})
    endif()
    get_property(multiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(multiConfig)
        set(outputDir "${binaryDir}/$<CONFIG>/shaders")
    else()
        set(outputDir "${binaryDir}/shaders")
    endif()

    set(outputs "")
    set(sources "")
    foreach(file IN LISTS ARG_FILES)
        get_filename_component(source ${file} ABSOLUTE)
        get_filename_component(sourceDir ${source} DIRECTORY)
        get_filename_component(fileName ${source} NAME)

        # Triangle.vs.hlsl -> stem "Triangle.vs", stage "vs"
        if(NOT fileName MATCHES "^(.+)\\.(vs|ps|cs)\\.hlsl$")
            message(FATAL_ERROR "lattice_add_shaders(${target}): ${fileName} is not named "
                                "<Name>.<vs|ps|cs>.hlsl")
        endif()
        set(stem "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
        set(stage ${CMAKE_MATCH_2})

        set(intermediateDir "${binaryDir}/shaders.dir/$<CONFIG>")
        set(dxil "${intermediateDir}/${stem}.dxil")
        set(depfile "${intermediateDir}/${stem}.dxil.d")
        set(output "${outputDir}/${stem}.d3d12.shader")

        # -MF only writes the list of included files, it does not compile: two calls.
        # $<SEMICOLON> keeps the Debug flags in one list item until COMMAND_EXPAND_LISTS splits them.
        set(flags -HV 2021 -WX -Zpc -E main -T ${stage}_6_0 -I ${sourceDir}
            "$<IF:$<CONFIG:Debug>,-Od$<SEMICOLON>-Zi$<SEMICOLON>-Qembed_debug,-O3>")
        add_custom_command(
            OUTPUT ${output}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDir} ${intermediateDir}
            COMMAND ${LATTICE_DXC} ${flags} -Fo ${dxil} -MF ${depfile} ${source}
            COMMAND ${LATTICE_DXC} ${flags} -Fo ${dxil} ${source}
            COMMAND $<TARGET_FILE:lattice_shader_tool> --dxc-dir ${dxcDir} --stage ${stage}
                    --input ${dxil} --output ${output} --source ${source}
            MAIN_DEPENDENCY ${source}
            # The tool is built first, and a new tool rewrites every .shader file.
            DEPENDS lattice_shader_tool
            DEPFILE ${depfile}
            COMMENT "Compiling shader ${fileName}"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()

    add_custom_target(${target}_shaders DEPENDS ${outputs} SOURCES ${sources})
    set_target_properties(${target}_shaders PROPERTIES FOLDER Shaders)
    add_dependencies(${target} ${target}_shaders)
endfunction()

# ---------------------------------------------------------------------------------------------------
# Assets: images and other data files
# ---------------------------------------------------------------------------------------------------

# lattice_add_assets(<target> FILES <file> ...)
#
# Copies each file into the assets/ folder next to <target>'s executable, without its folders, and
# again whenever it changes. The program finds it from platform::executableDirectory().
function(lattice_add_assets target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "FILES")

    if(NOT ARG_FILES)
        message(FATAL_ERROR "lattice_add_assets(${target}): no FILES")
    endif()

    # The executable's folder, as in lattice_add_shaders.
    get_target_property(binaryDir ${target} BINARY_DIR)
    get_target_property(runtimeDir ${target} RUNTIME_OUTPUT_DIRECTORY)
    if(runtimeDir)
        set(binaryDir ${runtimeDir})
    endif()
    get_property(multiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(multiConfig)
        set(outputDir "${binaryDir}/$<CONFIG>/assets")
    else()
        set(outputDir "${binaryDir}/assets")
    endif()

    set(outputs "")
    set(sources "")
    foreach(file IN LISTS ARG_FILES)
        get_filename_component(source ${file} ABSOLUTE)
        get_filename_component(fileName ${source} NAME)
        set(output "${outputDir}/${fileName}")
        add_custom_command(
            OUTPUT ${output}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDir}
            COMMAND ${CMAKE_COMMAND} -E copy ${source} ${output}
            MAIN_DEPENDENCY ${source}
            COMMENT "Copying asset ${fileName}"
            VERBATIM
        )
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()

    add_custom_target(${target}_assets DEPENDS ${outputs} SOURCES ${sources})
    set_target_properties(${target}_assets PROPERTIES FOLDER Assets)
    add_dependencies(${target} ${target}_assets)
endfunction()
