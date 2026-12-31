lattice_add_tests(VulkanRHI DEVICE
    LIBRARIES Lattice::VulkanRHI
    FILES
        BufferTests.cpp
        CommandListTests.cpp
        ConstantAllocatorTests.cpp
        DescriptorPoolsTests.cpp
        DeviceTests.cpp
        DrawTests.cpp
        FunctionsTests.cpp
        InstanceTests.cpp
        LogicalDeviceTests.cpp
        MemoryAllocatorTests.cpp
        PhysicalDeviceTests.cpp
        PipelineLayoutTests.cpp
        PipelineTests.cpp
        QueueTests.cpp
        SamplerTests.cpp
        SurfaceTests.cpp
        SwapChainTests.cpp
        TextureTests.cpp
        UploaderTests.cpp
        WindowSwapChainTests.cpp
)
