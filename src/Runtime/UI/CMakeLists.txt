# UI: the interface of the editor and of the games (ADR-0029, section 7). It knows nothing of scenes nor of the editor.
# Its shaders, in Shaders/, are compiled for each program by lattice_add_surfaces.
lattice_add_module(UI
    SOURCES
        Private/source/UI/DrawList.cpp
        Private/source/UI/Painter.cpp
        Private/source/UI/Rect.cpp
    HEADERS
        Public/include/UI/DrawList.h
        Public/include/UI/Painter.h
        Public/include/UI/Rect.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::RHI
)
