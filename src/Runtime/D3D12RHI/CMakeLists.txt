# D3D12RHI: the Direct3D 12 backend of the RHI (ADR-0016). Windows only.
lattice_add_module(D3D12RHI
    SOURCES
        Private/source/D3D12/Device.cpp
        Private/source/D3D12/SwapChain.cpp
        Private/source/D3D12/CommandList.cpp
        Private/source/D3D12/ConstantAllocator.cpp
    HEADERS
        Public/include/D3D12/Device.h
        Public/include/D3D12/Buffer.h
        Public/include/D3D12/Texture.h
        Public/include/D3D12/Pipeline.h
        Public/include/D3D12/ConstantAllocator.h
        Private/include/D3D12/SwapChain.h
        Private/include/D3D12/CommandList.h
        Private/include/D3D12/Format.h
    PUBLIC_DEPS
        Lattice::RHI
        d3d12
        dxgi
        dxguid
    PRIVATE_DEPS
        Lattice::Core
    # Device.h includes <d3d12.h>, hence <windows.h>: no min/max macros, no rarely used parts.
    PUBLIC_DEFINITIONS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)
