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

# The DXC that writes SPIR-V, for Vulkan (ADR-0027, section 6): the one of the Windows SDK cannot. Only looked for in
# the Vulkan SDK, because the first dxc of the PATH is often the other one.
find_program(LATTICE_DXC_SPIRV NAMES dxc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" NO_DEFAULT_PATH
             DOC "Path to the dxc of the Vulkan SDK, which writes SPIR-V")
# Its headers, for the VulkanRHI module. Nothing is linked: vulkan-1.dll comes with the driver.
find_path(LATTICE_VULKAN_INCLUDE_DIR NAMES vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include" "$ENV{VULKAN_SDK}/include"
          NO_DEFAULT_PATH DOC "Folder of vulkan/vulkan.h, in the Vulkan SDK")
if(LATTICE_DXC_SPIRV AND LATTICE_VULKAN_INCLUDE_DIR)
    message(STATUS "Lattice: SPIR-V compiler ${LATTICE_DXC_SPIRV}")
elseif(LATTICE_REQUIRE_VULKAN)
    message(FATAL_ERROR "Lattice: the dxc or the headers of the Vulkan SDK were not found. Install the SDK and open a "
                        "new terminal, or set LATTICE_DXC_SPIRV and LATTICE_VULKAN_INCLUDE_DIR.")
else()
    message(STATUS "Lattice: Vulkan SDK not found, Vulkan is left out")
endif()

# The folder of <target>'s executable, as the build lays it out: <binary dir>/<Config>/ with Visual
# Studio, <binary dir>/ with single-configuration generators. OUTPUT cannot use $<TARGET_FILE_DIR>.
# baseVar receives the same folder without the configuration.
function(_lattice_executable_dir target baseVar dirVar)
    get_target_property(binaryDir ${target} BINARY_DIR)
    get_target_property(runtimeDir ${target} RUNTIME_OUTPUT_DIRECTORY)
    if(runtimeDir)
        set(binaryDir ${runtimeDir})
    endif()
    set(${baseVar} "${binaryDir}" PARENT_SCOPE)
    get_property(multiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(multiConfig)
        set(${dirVar} "${binaryDir}/$<CONFIG>" PARENT_SCOPE)
    else()
        set(${dirVar} "${binaryDir}" PARENT_SCOPE)
    endif()
endfunction()

# How DXC writes SPIR-V (ADR-0027, section 6): the structs have the same bytes as in D3D12, an image has the format
# the C++ gave it, and SV_VertexID and SV_InstanceID count from 0 at each draw, as in D3D12.
# HLSL has four rows of registers and Vulkan one: b is at 0, t at 8, s at 32 and u at 40. These are the numbers of
# rhi::spirvBinding, and lattice_shader_tool stops the build if they differ.
set(LATTICE_SPIRV_FLAGS -spirv -fspv-target-env=vulkan1.3 -fvk-use-dx-layout -fspv-use-unknown-image-format
    -fvk-support-nonzero-base-vertex -fvk-support-nonzero-base-instance
    -fvk-b-shift 0 0 -fvk-t-shift 8 0 -fvk-s-shift 32 0 -fvk-u-shift 40 0)

# The command that compiles one shader for <target>, common to lattice_add_shaders and
# lattice_add_surfaces: for D3D12, and for Vulkan if its SDK is there.
#     STEM          <Name>.<stage>, the start of the names of the files it writes
#     STAGE         vs, ps or cs
#     KIND          shader, or surface: the tool then checks the slots it reads (ADR-0021)
#     COMPILED      the file given to DXC
#     SOURCE        the file its author edits, named in the messages; often the same
#     INCLUDE_DIRS  where #include looks
#     OUTPUT        the variable that receives the paths of the .shader files
function(_lattice_add_shader_command target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "STEM;STAGE;KIND;COMPILED;SOURCE;OUTPUT" "INCLUDE_DIRS")

    if(NOT TARGET lattice_shader_tool)
        message(FATAL_ERROR "Shaders of ${target}: the lattice_shader_tool target does not exist")
    endif()

    # The tool loads dxcompiler.dll from the folder of dxc.exe.
    get_filename_component(dxcDir ${LATTICE_DXC} DIRECTORY)

    _lattice_executable_dir(${target} binaryDir executableDir)
    set(outputDir "${executableDir}/shaders")
    set(intermediateDir "${binaryDir}/shaders.dir/$<CONFIG>")
    set(dxil "${intermediateDir}/${ARG_STEM}.dxil")
    set(depfile "${intermediateDir}/${ARG_STEM}.dxil.d")
    set(d3d12Output "${outputDir}/${ARG_STEM}.d3d12.shader")
    set(output ${d3d12Output})
    get_filename_component(fileName ${ARG_SOURCE} NAME)

    set(includes "")
    foreach(dir IN LISTS ARG_INCLUDE_DIRS)
        list(APPEND includes -I ${dir})
    endforeach()

    # -MF only writes the list of included files, it does not compile: two calls.
    # $<SEMICOLON> keeps the Debug flags in one list item until COMMAND_EXPAND_LISTS splits them.
    set(commonFlags -HV 2021 -WX -Zpc -E main -T ${ARG_STAGE}_6_0 ${includes})
    set(flags ${commonFlags} "$<IF:$<CONFIG:Debug>,-Od$<SEMICOLON>-Zi$<SEMICOLON>-Qembed_debug,-O3>")

    # The same shader for Vulkan. The tool writes both files in one run: it finds the bindings in the DXIL.
    set(spirvCommand "")
    set(spirvOptions "")
    if(LATTICE_DXC_SPIRV)
        set(spirv "${intermediateDir}/${ARG_STEM}.spv")
        set(spirvOutput "${outputDir}/${ARG_STEM}.vulkan.shader")
        # -O1 in Debug, not -Od, which leaves in the SPIR-V the resources the shader never reads: the pipeline does
        # not have them.
        set(spirvCommand COMMAND ${LATTICE_DXC_SPIRV} ${commonFlags} ${LATTICE_SPIRV_FLAGS}
            "$<IF:$<CONFIG:Debug>,-O1$<SEMICOLON>-Zi,-O3>" -Fo ${spirv} ${ARG_COMPILED})
        set(spirvOptions --spirv ${spirv} --spirv-output ${spirvOutput})
        list(APPEND output ${spirvOutput})
    endif()

    add_custom_command(
        OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDir} ${intermediateDir}
        COMMAND ${LATTICE_DXC} ${flags} -Fo ${dxil} -MF ${depfile} ${ARG_COMPILED}
        COMMAND ${LATTICE_DXC} ${flags} -Fo ${dxil} ${ARG_COMPILED}
        ${spirvCommand}
        COMMAND $<TARGET_FILE:lattice_shader_tool> --dxc-dir ${dxcDir} --stage ${ARG_STAGE} --kind ${ARG_KIND}
                --input ${dxil} --output ${d3d12Output} --source ${ARG_SOURCE} ${spirvOptions}
        MAIN_DEPENDENCY ${ARG_SOURCE}
        # The tool is built first, and a new tool rewrites every .shader file.
        DEPENDS lattice_shader_tool ${ARG_COMPILED}
        DEPFILE ${depfile}
        COMMENT "Compiling shader ${fileName}"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    set(${ARG_OUTPUT} "${output}" PARENT_SCOPE)
endfunction()

# lattice_add_shaders(<target>
#     FILES <Name>.<stage>.hlsl ...   stage: vs, ps or cs; entry point: main
# )
#
# Compiles each shader at build time into the shaders/ folder next to <target>'s executable
# (ADR-0017): DXC writes Triangle.vs.dxil in the build's shaders.dir/, then lattice_shader_tool
# reads its reflection and writes shaders/Triangle.vs.d3d12.shader (ADR-0018, section 4).
# With the Vulkan SDK, it also makes shaders/Triangle.vs.vulkan.shader from the same source (ADR-0027, section 6).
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
        _lattice_add_shader_command(${target} STEM ${CMAKE_MATCH_1}.${CMAKE_MATCH_2} STAGE ${CMAKE_MATCH_2}
            KIND shader COMPILED ${source} SOURCE ${source} INCLUDE_DIRS ${sourceDir} OUTPUT output)
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()

    add_custom_target(${target}_shaders DEPENDS ${outputs} SOURCES ${sources})
    set_target_properties(${target}_shaders PROPERTIES FOLDER Shaders)
    add_dependencies(${target} ${target}_shaders)
endfunction()

# lattice_add_surfaces(<target>
#     FILES <Name>.surface.hlsl ...   optional: without it, only the surface of the engine
# )
#
# Compiles surface shaders into the shaders/ folder next to <target>'s executable (ADR-0021,
# section 5), with the Standard surface and the shaders of the engine: a program that uses the
# Renderer calls it once, even without a surface of its own. Crate.surface.hlsl gives
# shaders/Crate.surface.ps.d3d12.shader. Its masked materials use two more, which only find the holes
# (ADR-0026, section 7): Crate.surface.mask.ps for the depth, Crate.surface.shadow.ps for the shadow maps.
# It also copies the font of the interface into fonts/, next to shaders/.
#
# Each file is compiled between SurfaceBefore.hlsli and SurfaceAfter.hlsli, or SurfaceMask.hlsli. It is included, not
# copied: an error names it, with the right line. The build also fails if it reads a slot of the
# engine.
function(lattice_add_surfaces target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "FILES")

    if(NOT LATTICE_DXC)
        return()
    endif()

    get_filename_component(engineDir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/Runtime/Renderer/Shaders" ABSOLUTE)
    _lattice_executable_dir(${target} binaryDir executableDir)

    # The shaders of the engine: the vertex shader of the surfaces, the two of the tone
    # mapping, the one that measures the brightness of the image, those of the temporal anti-aliasing, those
    # of the shadows and those of the sky.
    set(outputs "")
    set(sources "${engineDir}/SurfaceBefore.hlsli" "${engineDir}/SurfaceAfter.hlsli"
        "${engineDir}/SurfaceVertex.hlsli" "${engineDir}/SurfaceMask.hlsli" "${engineDir}/MaskInterpolants.hlsli" "${engineDir}/Motion.hlsli"
        "${engineDir}/Lighting.hlsli" "${engineDir}/ShadowMaps.hlsli" "${engineDir}/ShadowObjects.hlsli"
        "${engineDir}/ShadowGiving.hlsli" "${engineDir}/LatticeShadows.hlsli" "${engineDir}/Atmosphere.hlsli"
        "${engineDir}/Sky.hlsli" "${engineDir}/SkyLighting.hlsli" "${engineDir}/Reflections.hlsli"
        "${engineDir}/CubeFaces.hlsli" "${engineDir}/ScreenReflections.hlsli")
    foreach(stem IN ITEMS LatticeSurface.vs LatticeFullScreen.vs LatticeToneMapping.ps LatticeHistogram.cs
            LatticeMotion.vs LatticeMotion.ps LatticeMotionMask.vs LatticeDepthCopy.ps LatticeTemporal.cs
            LatticeShadowAsk.cs LatticeShadowKeep.cs LatticeShadowCoarsen.cs LatticeShadowForget.cs LatticeShadowClaim.cs LatticeShadowSort.cs
            LatticeShadowGive.cs LatticeShadowChoose.cs LatticeShadowClear.vs LatticeShadow.vs
            LatticeShadowMask.vs
            LatticeAirTransmittance.cs LatticeAirScattered.cs LatticeSkyView.cs LatticeSky.ps LatticeSkyMotion.ps
            LatticeSkyCube.cs LatticeSkyBlur.cs LatticeSkyColors.cs LatticeReflectionTable.cs
            LatticeDepthCopyLevel.cs LatticeDepthReduce.cs LatticeImageHalf.cs LatticeImageBlur.cs)
        string(REGEX MATCH "[^.]+$" stage ${stem})
        set(source "${engineDir}/${stem}.hlsl")
        _lattice_add_shader_command(${target} STEM ${stem} STAGE ${stage}
            KIND shader COMPILED ${source} SOURCE ${source} INCLUDE_DIRS ${engineDir} OUTPUT output)
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()

    # Those of the interface (ADR-0029, section 7).
    get_filename_component(uiDir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/Runtime/UI/Shaders" ABSOLUTE)
    foreach(stem IN ITEMS LatticeInterface.vs LatticeInterface.ps LatticeInterfaceImage.ps)
        string(REGEX MATCH "[^.]+$" stage ${stem})
        set(source "${uiDir}/${stem}.hlsl")
        _lattice_add_shader_command(${target} STEM ${stem} STAGE ${stage}
            KIND shader COMPILED ${source} SOURCE ${source} INCLUDE_DIRS ${uiDir} OUTPUT output)
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()

    set(names "")
    foreach(file IN ITEMS "${engineDir}/Standard.surface.hlsl" LISTS ARG_FILES)
        get_filename_component(source ${file} ABSOLUTE)
        get_filename_component(sourceDir ${source} DIRECTORY)
        get_filename_component(fileName ${source} NAME)
        if(NOT fileName MATCHES "^(.+)\\.surface\\.hlsl$")
            message(FATAL_ERROR "lattice_add_surfaces(${target}): ${fileName} is not named <Name>.surface.hlsl")
        endif()
        set(name ${CMAKE_MATCH_1})
        if(name IN_LIST names)
            message(FATAL_ERROR "lattice_add_surfaces(${target}): there are two surfaces named ${name} "
                                "(Standard is the one of the engine)")
        endif()
        list(APPEND names ${name})

        # Written only when it changes: running CMake again does not compile everything again.
        foreach(variant IN ITEMS surface surface.mask surface.shadow)
            set(define "")
            set(after "SurfaceMask.hlsli")
            if(variant STREQUAL "surface")
                set(after "SurfaceAfter.hlsli")
            elseif(variant STREQUAL "surface.shadow")
                set(define "#define LATTICE_SHADOW\n")
            endif()
            set(wrapper "${binaryDir}/shaders.dir/${name}.${variant}.ps.hlsl")
            file(CONFIGURE OUTPUT ${wrapper} CONTENT
"// Written by lattice_add_surfaces: edit ${fileName}.
${define}#include \"SurfaceBefore.hlsli\"
#include \"${source}\"
#include \"${after}\"
" @ONLY)
            _lattice_add_shader_command(${target} STEM ${name}.${variant}.ps STAGE ps
                KIND surface COMPILED ${wrapper} SOURCE ${source} INCLUDE_DIRS ${engineDir} ${sourceDir} OUTPUT output)
            list(APPEND outputs ${output})
        endforeach()
        list(APPEND sources ${source})
    endforeach()

    # The font of the interface, in fonts/ (ADR-0029, section 7).
    get_filename_component(font "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/roboto/Roboto-Regular.ttf" ABSOLUTE)
    set(output "${executableDir}/fonts/Roboto-Regular.ttf")
    add_custom_command(
        OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${executableDir}/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy ${font} ${output}
        MAIN_DEPENDENCY ${font}
        COMMENT "Copying font Roboto-Regular.ttf"
        VERBATIM
    )
    list(APPEND outputs ${output})
    list(APPEND sources ${font})

    add_custom_target(${target}_surfaces DEPENDS ${outputs} SOURCES ${sources})
    set_target_properties(${target}_surfaces PROPERTIES FOLDER Shaders)
    add_dependencies(${target} ${target}_surfaces)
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

    _lattice_executable_dir(${target} binaryDir executableDir)
    set(outputDir "${executableDir}/assets")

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

# lattice_add_motifs(<target>
#     FILES <file.gltf|file.glb|file.fbx|file.obj> ...
#     SCALE <metres>    optional: the size of one unit of these files, for the ones not in metres. An FBX file is
#                       already converted from the unit it gives
#     FLIP_GREEN        optional: their normal maps were made for DirectX or Unreal, whose green goes down
# )
#
# Turns each model into assets/<Name>.lmotif next to <target>'s executable (ADR-0026, section 2), with
# lattice_asset_tool. It runs again when the model, one of the files it reads (.bin, .mtl, images) or the tool changes, and
# a model that cannot be read fails the build. Call it once per set of options.
function(lattice_add_motifs target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "FLIP_GREEN" "SCALE" "FILES")

    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "lattice_add_motifs(${target}): unknown arguments ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT ARG_FILES)
        message(FATAL_ERROR "lattice_add_motifs(${target}): no FILES")
    endif()
    if(NOT TARGET lattice_asset_tool)
        message(FATAL_ERROR "Motifs of ${target}: the lattice_asset_tool target does not exist")
    endif()

    set(options "")
    if(DEFINED ARG_SCALE)
        list(APPEND options --scale ${ARG_SCALE})
    endif()
    if(ARG_FLIP_GREEN)
        list(APPEND options --flip-green)
    endif()

    _lattice_executable_dir(${target} binaryDir executableDir)
    set(outputDir "${executableDir}/assets")
    set(intermediateDir "${binaryDir}/assets.dir/$<CONFIG>")

    get_target_property(names ${target} LATTICE_MOTIFS)
    if(NOT names)
        set(names "")
    endif()
    set(outputs "")
    set(sources "")
    foreach(file IN LISTS ARG_FILES)
        get_filename_component(source ${file} ABSOLUTE)
        get_filename_component(fileName ${source} NAME)
        get_filename_component(name ${source} NAME_WLE)

        # Two files would write the same .lmotif. Windows does not see the case.
        string(TOLOWER ${name} lowerName)
        if(lowerName IN_LIST names)
            message(FATAL_ERROR "lattice_add_motifs(${target}): there are two models named ${name}")
        endif()
        list(APPEND names ${lowerName})

        set(output "${outputDir}/${name}.lmotif")
        set(depfile "${intermediateDir}/${name}.lmotif.d")
        add_custom_command(
            OUTPUT ${output}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${outputDir} ${intermediateDir}
            COMMAND $<TARGET_FILE:lattice_asset_tool> --input ${source} --output ${output} --depfile ${depfile} ${options}
            MAIN_DEPENDENCY ${source}
            # The tool is built first, and a new tool converts every model again.
            DEPENDS lattice_asset_tool
            DEPFILE ${depfile}
            COMMENT "Converting model ${fileName}"
            VERBATIM
        )
        list(APPEND outputs ${output})
        list(APPEND sources ${source})
    endforeach()
    set_target_properties(${target} PROPERTIES LATTICE_MOTIFS "${names}")

    # One target per call: <target>_motifs, <target>_motifs_2...
    set(motifsTarget ${target}_motifs)
    set(number 1)
    while(TARGET ${motifsTarget})
        math(EXPR number "${number} + 1")
        set(motifsTarget ${target}_motifs_${number})
    endwhile()
    add_custom_target(${motifsTarget} DEPENDS ${outputs} SOURCES ${sources})
    set_target_properties(${motifsTarget} PROPERTIES FOLDER Assets)
    add_dependencies(${target} ${motifsTarget})
endfunction()
