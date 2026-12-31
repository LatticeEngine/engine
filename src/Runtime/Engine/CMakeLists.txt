# Engine: the application and its main loop (ADR-0013, sections 7 and 8; ADR-0014), and since
# ADR-0016 the device and the swap chain of its window, and since ADR-0021 the Renderer of its scene.
# Since ADR-0026, it owns the AssetManager.
lattice_add_module(Engine
    SOURCES
        Private/source/Engine/Application.cpp
        Private/source/Engine/GameLibrary.cpp
        Private/source/Engine/Project.cpp
    HEADERS
        Public/include/Engine/Application.h
        Public/include/Engine/Game.h
        Public/include/Engine/GameLibrary.h
        Public/include/Engine/Project.h
    PUBLIC_DEPS
        Lattice::Asset
        Lattice::Core
        Lattice::Platform
        Lattice::Scene
        Lattice::RHI
        Lattice::Renderer
        Lattice::UI
)
