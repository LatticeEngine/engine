# Renderer: draws a scene (ADR-0021). It only knows the RHI's interface, never a backend. Its shaders,
# in Shaders/, are compiled for each program by lattice_add_surfaces.
lattice_add_module(Renderer
    SOURCES
        Private/source/Renderer/Camera.cpp
        Private/source/Renderer/Light.cpp
        Private/source/Renderer/Material.cpp
        Private/source/Renderer/Mesh.cpp
        Private/source/Renderer/MeshRenderer.cpp
        Private/source/Renderer/Renderer.cpp
        Private/source/Renderer/Shapes.cpp
        Private/source/Renderer/Surface.cpp
    HEADERS
        Private/include/Renderer/Surface.h
        Private/include/Renderer/SurfaceConstants.h
        Public/include/Renderer/Camera.h
        Public/include/Renderer/Light.h
        Public/include/Renderer/Material.h
        Public/include/Renderer/Mesh.h
        Public/include/Renderer/MeshRenderer.h
        Public/include/Renderer/Renderer.h
        Public/include/Renderer/Shapes.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Geometry
        Lattice::Scene
        Lattice::RHI
)
