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

# The models, converted into assets/*.motif (ADR-0026): one of each format. Assets/README.md says where they come from.
lattice_add_motifs(lattice_app FILES
    Assets/Car.glb
    Assets/Fern.fbx
)
# An OBJ file does not say its unit: a cow of 1.7 units becomes one of 85 cm.
lattice_add_motifs(lattice_app FILES
    Assets/Spot.obj
    SCALE 0.5
)
