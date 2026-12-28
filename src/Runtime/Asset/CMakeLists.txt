# Asset: what is loaded from files made by the tools, and shared by the objects of a scene (ADR-0026,
# section 8).
lattice_add_module(Asset
    SOURCES
        Private/source/Asset/MotifFile.cpp
    HEADERS
        Public/include/Asset/MotifFile.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Renderer
)
