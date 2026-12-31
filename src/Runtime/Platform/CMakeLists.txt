# Platform: events, input, and later the window (ADR-0013, ADR-0014).
# The only module allowed to include <windows.h> (in its Windows sources, from step 3).
lattice_add_module(Platform
    SOURCES
        Private/source/Platform/Input.cpp
        Private/source/Platform/Windows/Win32Clipboard.cpp
        Private/source/Platform/Windows/Win32DynamicLibrary.cpp
        Private/source/Platform/Windows/Win32EventQueue.cpp
        Private/source/Platform/Windows/Win32FileDialog.cpp
        Private/source/Platform/Windows/Win32Input.cpp
        Private/source/Platform/Windows/Win32Platform.cpp
        Private/source/Platform/Windows/Win32Process.cpp
        Private/source/Platform/Windows/Win32Text.cpp
        Private/source/Platform/Windows/Win32Window.cpp
    HEADERS
        Public/include/Platform/Cursor.h
        Public/include/Platform/DynamicLibrary.h
        Public/include/Platform/Event.h
        Public/include/Platform/FileDialog.h
        Public/include/Platform/Input.h
        Public/include/Platform/Key.h
        Public/include/Platform/MouseButton.h
        Public/include/Platform/Platform.h
        Public/include/Platform/Process.h
        Public/include/Platform/Window.h
        Public/include/Platform/Windows/Win32Input.h
        Private/include/Platform/Windows/Win32EventQueue.h
        Private/include/Platform/Windows/Win32Text.h
    PUBLIC_DEPS
        Lattice::Core
)

# Windows' macros in their UTF-16 version (IDC_ARROW, MAKEINTRESOURCE...), to match the ...W
# functions the sources call. Private: only the module's sources include <windows.h>.
if(WIN32)
    target_compile_definitions(lattice_platform PRIVATE UNICODE _UNICODE)
endif()
