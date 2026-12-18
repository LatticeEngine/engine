# Scene: nodes, components, transforms (ADR-0012).
lattice_add_module(Scene
    SOURCES
        Private/source/Scene/Node.cpp
        Private/source/Scene/Scene.cpp
        Private/source/Scene/Transform.cpp
    HEADERS
        Public/include/Scene/Component.h
        Public/include/Scene/Node.h
        Public/include/Scene/NodeHandle.h
        Public/include/Scene/Scene.h
        Public/include/Scene/Transform.h
    PUBLIC_DEPS
        Lattice::Core
)
