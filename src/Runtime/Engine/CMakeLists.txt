# Engine: the application and its main loop (ADR-0013, sections 7 and 8; ADR-0014).
lattice_add_module(Engine
    SOURCES
        Private/source/Engine/Application.cpp
    HEADERS
        Public/include/Engine/Application.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Platform
        Lattice::Scene
)
