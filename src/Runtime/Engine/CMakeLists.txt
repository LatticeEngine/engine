# Engine: the application and its main loop (ADR-0013, sections 7 and 8; ADR-0014), and since
# ADR-0016 the device and the swap chain of its window, and since ADR-0021 the Renderer of its scene.
# Also turns images into textures (ADR-0020), and since ADR-0026 owns the AssetManager.
lattice_add_module(Engine
    SOURCES
        Private/source/Engine/Application.cpp
        Private/source/Engine/GameLibrary.cpp
        Private/source/Engine/ImageTexture.cpp
    HEADERS
        Public/include/Engine/Application.h
        Public/include/Engine/GameLibrary.h
        Public/include/Engine/ImageTexture.h
    PUBLIC_DEPS
        Lattice::Asset
        Lattice::Core
        Lattice::Image
        Lattice::Platform
        Lattice::Scene
        Lattice::RHI
        Lattice::Renderer
)
