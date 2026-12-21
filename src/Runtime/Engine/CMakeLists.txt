# Engine: the application and its main loop (ADR-0013, sections 7 and 8; ADR-0014), and since
# ADR-0016 the device and the swap chain of its window.
lattice_add_module(Engine
    SOURCES
        Private/source/Engine/Application.cpp
    HEADERS
        Public/include/Engine/Application.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Platform
        Lattice::Scene
        Lattice::RHI
)
