# The test application: the demo scene of ADR-0021.
add_executable(lattice_app main.cpp)
target_link_libraries(lattice_app PRIVATE Lattice::Engine lattice_warnings)

# The shaders of the engine and the surface of the floor, compiled into shaders/ next to
# lattice_app.exe (ADR-0021, section 5).
lattice_add_surfaces(lattice_app FILES
    Surfaces/Floor.surface.hlsl
)

# The images, copied into assets/ next to lattice_app.exe (ADR-0020).
lattice_add_assets(lattice_app FILES
    Assets/Crate.png
    Assets/TileNormals.png
)

# The models, converted into assets/*.motif (ADR-0026).
lattice_add_motifs(lattice_app FILES
    Assets/Car.glb
)
