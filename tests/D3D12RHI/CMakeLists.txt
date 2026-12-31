lattice_add_tests(D3D12RHI DEVICE
    LIBRARIES Lattice::D3D12RHI
    FILES
        BufferTests.cpp
        ComputePipelineTests.cpp
        ConstantAllocatorTests.cpp
        DescriptorHeapsTests.cpp
        DeviceTests.cpp
        PipelineTests.cpp
        QueueTests.cpp
        RootSignatureTests.cpp
        SamplerTests.cpp
        SwapChainTests.cpp
        TextureTests.cpp
        TextureViewsTests.cpp
        UploadTests.cpp
)
