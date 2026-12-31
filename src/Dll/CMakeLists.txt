# Lattice.dll: all the modules in one DLL, for the editor and the DLL of a game, which must share one engine
# (ADR-0029, section 9). A game given to players does not use it: it links to the modules.
#
# Link to Lattice::Dll, and never to a module as well: the program would then have the engine twice.
set(modules core geometry image scene ui platform rhi renderer d3d12rhi asset engine)
if(TARGET lattice_vulkanrhi)
    list(APPEND modules vulkanrhi)
endif()

# The object files of the modules: nothing is compiled again.
set(objects "")
foreach(module IN LISTS modules)
    list(APPEND objects $<TARGET_OBJECTS:lattice_${module}>)
endforeach()

add_library(lattice_dll SHARED ${objects})
add_library(Lattice::Dll ALIAS lattice_dll)
set_target_properties(lattice_dll PROPERTIES
    OUTPUT_NAME Lattice
    LINKER_LANGUAGE CXX
    FOLDER Runtime
    # Every function is visible from outside, without LATTICE_API on each class. Not the variables.
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)

# What a module gives to its users, except the module itself.
foreach(module IN LISTS modules)
    target_include_directories(lattice_dll INTERFACE $<TARGET_PROPERTY:lattice_${module},INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(lattice_dll INTERFACE $<TARGET_PROPERTY:lattice_${module},INTERFACE_COMPILE_DEFINITIONS>)
endforeach()
# The libraries of Windows that the modules use: object files do not carry them.
target_link_libraries(lattice_dll PRIVATE d3d12 dxgi)
target_compile_features(lattice_dll INTERFACE cxx_std_20)
