# lattice_shader_tool: turns a compiled .dxil into a .shader container, with the bindings found by
# reflection (ADR-0018, section 4). lattice_add_shaders runs it after DXC.

# What needs neither Windows nor DXC, so that lattice_tests can call it.
add_library(lattice_shader_tool_core STATIC
    Spirv.cpp
    Spirv.h
)
target_include_directories(lattice_shader_tool_core PUBLIC ${PROJECT_SOURCE_DIR}/src/Programs)
target_link_libraries(lattice_shader_tool_core PUBLIC Lattice::RHI PRIVATE lattice_warnings)

add_executable(lattice_shader_tool main.cpp)
target_link_libraries(lattice_shader_tool PRIVATE lattice_shader_tool_core Lattice::RHI lattice_warnings)

set_target_properties(lattice_shader_tool lattice_shader_tool_core PROPERTIES FOLDER Programs)
