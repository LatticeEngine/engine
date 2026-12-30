# Asset: what is loaded from files made by the tools, and shared by the objects of a scene (ADR-0026,
# section 8).
lattice_add_module(Asset
    SOURCES
        Private/source/Asset/AssetManager.cpp
        Private/source/Asset/FieldBytes.cpp
        Private/source/Asset/ImageTexture.cpp
        Private/source/Asset/MaterialFile.cpp
        Private/source/Asset/Motif.cpp
        Private/source/Asset/MotifFile.cpp
        Private/source/Asset/SceneConversion.cpp
        Private/source/Asset/SceneFile.cpp
    HEADERS
        Public/include/Asset/AssetManager.h
        Public/include/Asset/FieldBytes.h
        Public/include/Asset/ImageTexture.h
        Public/include/Asset/MaterialFile.h
        Public/include/Asset/Motif.h
        Public/include/Asset/MotifFile.h
        Public/include/Asset/SceneConversion.h
        Public/include/Asset/SceneFile.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Image
        Lattice::RHI
        Lattice::Renderer
        Lattice::Scene
)
