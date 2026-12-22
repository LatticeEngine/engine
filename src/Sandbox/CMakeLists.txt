# The test application.
add_executable(lattice_app main.cpp)
target_link_libraries(lattice_app PRIVATE Lattice::Engine lattice_warnings)

# The triangle's shaders, compiled into shaders/ next to lattice_app.exe (ADR-0017).
lattice_add_shaders(lattice_app FILES
    Shaders/Triangle.vs.hlsl
    Shaders/Triangle.ps.hlsl
)
