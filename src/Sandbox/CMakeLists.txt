# The test application.
add_executable(lattice_app main.cpp)
target_link_libraries(lattice_app PRIVATE Lattice::Engine lattice_warnings)

# The cube's shaders, compiled into shaders/ next to lattice_app.exe (ADR-0017).
lattice_add_shaders(lattice_app FILES
    Shaders/Cube.vs.hlsl
    Shaders/Cube.ps.hlsl
)

# The image on the cube, copied into assets/ next to lattice_app.exe (ADR-0020).
lattice_add_assets(lattice_app FILES
    Assets/Crate.png
)
