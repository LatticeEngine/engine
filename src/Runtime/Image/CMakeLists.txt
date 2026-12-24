# Image: images in CPU memory, loaded from files, and their mipmaps (ADR-0020, section 6). It knows
# neither the RHI nor the GPU.
lattice_add_module(Image
    SOURCES
        Private/source/Image/LoadImage.cpp
        Private/source/Image/Mipmaps.cpp
    HEADERS
        Public/include/Image/Image.h
    PUBLIC_DEPS
        Lattice::Core
)

# stb_image, for LoadImage.cpp only: no other module sees it.
target_include_directories(lattice_image SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/stb)
