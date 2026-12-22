# lattice_shader_tool: turns a compiled .dxil into a .shader container, with the bindings found by
# reflection (ADR-0018, section 4). lattice_add_shaders runs it after DXC.
add_executable(lattice_shader_tool main.cpp)
target_link_libraries(lattice_shader_tool PRIVATE Lattice::RHI lattice_warnings)
set_target_properties(lattice_shader_tool PROPERTIES FOLDER Programs)
