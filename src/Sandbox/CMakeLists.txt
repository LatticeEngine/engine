# The test application: the demo scene of ADR-0021.
add_executable(lattice_app main.cpp DemoScene.cpp DemoScene.h SandboxComponents.cpp SandboxComponents.h)
target_link_libraries(lattice_app PRIVATE Lattice::Engine lattice_warnings)

# The shaders of the engine and the surface of the floor, compiled into shaders/ next to
# lattice_app.exe (ADR-0021, section 5).
lattice_add_surfaces(lattice_app FILES
    Surfaces/Floor.surface.hlsl
)

# The images, the scene and its materials, copied into assets/ next to lattice_app.exe (ADR-0020, ADR-0029). The last two are
# written by the program itself: see DemoScene.h.
file(GLOB demoFiles CONFIGURE_DEPENDS Assets/*.lscene Assets/*.lmaterial)
lattice_add_assets(lattice_app FILES
    Assets/Crate.png
    Assets/TileNormals.png
    ${demoFiles}
)

# The models, converted into assets/*.lmotif (ADR-0026): one of each format. Assets/README.md says where they come from.
lattice_add_motifs(lattice_app FILES
    Assets/Car.glb
    Assets/Fern.fbx
)
# An OBJ file does not say its unit: a cow of 1.7 units becomes one of 85 cm.
lattice_add_motifs(lattice_app FILES
    Assets/Spot.obj
    SCALE 0.5
)

# The sandbox as a game (ADR-0029, section 10): Sandbox.exe, which only opens the scene, lattice_sandbox_game.dll for the editor, and the zip
# that "Build game" makes. Next to lattice_app.exe, whose shaders and assets they use.
lattice_add_game(lattice_sandbox
    NAME Sandbox
    PROJECT Sandbox.lattice
    SOURCES Game/Game.cpp SandboxComponents.cpp SandboxComponents.h
    ASSETS_OF lattice_app
    FILES Assets/README.md      # who made the models
)

# The same program as lattice_app, whose crate is moved by a DLL loaded again each time it is compiled (ADR-0029, section 9). Next to
# lattice_app.exe, it reads the same shaders/ and assets/. Not in the package: players get no DLL of ours.
if(TARGET lattice_dll)
    add_executable(lattice_app_live main.cpp LiveComponent.cpp LiveComponent.h DemoScene.cpp DemoScene.h SandboxComponents.cpp SandboxComponents.h)
    target_compile_definitions(lattice_app_live PRIVATE SANDBOX_GAME="$<TARGET_FILE_NAME:lattice_sandbox_game>")
    target_link_libraries(lattice_app_live PRIVATE Lattice::Dll lattice_warnings)
    add_dependencies(lattice_app_live lattice_app lattice_sandbox_game)

    # Windows looks for a DLL in the folder of the program.
    add_custom_command(TARGET lattice_app_live POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lattice_dll> $<TARGET_FILE_DIR:lattice_app_live>
        VERBATIM
    )
endif()

# What the package holds (ADR-0028): the program and the three folders it reads.
install(TARGETS lattice_app RUNTIME DESTINATION .)
install(DIRECTORY
    "$<TARGET_FILE_DIR:lattice_app>/shaders"
    "$<TARGET_FILE_DIR:lattice_app>/assets"
    "$<TARGET_FILE_DIR:lattice_app>/fonts"
    DESTINATION .
)
install(FILES Package/README.txt DESTINATION .)
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME Lattice.txt)
install(FILES ${PROJECT_SOURCE_DIR}/third_party/stb/LICENSE DESTINATION licenses RENAME stb.txt)
install(FILES ${PROJECT_SOURCE_DIR}/third_party/roboto/LICENSE DESTINATION licenses RENAME Roboto.txt)
install(FILES Assets/README.md DESTINATION licenses RENAME Models.md)

# The DLLs of the C++ runtime, for the machines without Visual C++.
if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    include(InstallRequiredSystemLibraries)
endif()
