# UI: the interface of the editor and of the games (ADR-0029, section 7). It knows nothing of scenes nor of the editor.
# Its shaders, in Shaders/, are compiled for each program by lattice_add_surfaces.
lattice_add_module(UI
    SOURCES
        Private/source/UI/Button.cpp
        Private/source/UI/DrawList.cpp
        Private/source/UI/Font.cpp
        Private/source/UI/GlyphAtlas.cpp
        Private/source/UI/Interface.cpp
        Private/source/UI/LogLines.cpp
        Private/source/UI/LogView.cpp
        Private/source/UI/Painter.cpp
        Private/source/UI/Panel.cpp
        Private/source/UI/Pinned.cpp
        Private/source/UI/Rect.cpp
        Private/source/UI/RowPacker.cpp
        Private/source/UI/ScrollBar.cpp
        Private/source/UI/Shortcut.cpp
        Private/source/UI/Splitter.cpp
        Private/source/UI/Stack.cpp
        Private/source/UI/Text.cpp
        Private/source/UI/TextField.cpp
        Private/source/UI/Widget.cpp
    HEADERS
        Public/include/UI/Button.h
        Public/include/UI/Canvas.h
        Public/include/UI/DrawList.h
        Public/include/UI/Font.h
        Public/include/UI/GlyphAtlas.h
        Public/include/UI/Interface.h
        Public/include/UI/LogLines.h
        Public/include/UI/LogView.h
        Public/include/UI/Painter.h
        Public/include/UI/Panel.h
        Public/include/UI/Pinned.h
        Public/include/UI/Rect.h
        Public/include/UI/RowPacker.h
        Public/include/UI/ScrollBar.h
        Public/include/UI/Splitter.h
        Public/include/UI/Stack.h
        Public/include/UI/Text.h
        Public/include/UI/TextField.h
        Public/include/UI/Widget.h
        Private/include/UI/Shortcut.h
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Platform
        Lattice::RHI
)

# stb_truetype, for Font.cpp only: no other file sees it.
target_include_directories(lattice_ui SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/stb)
