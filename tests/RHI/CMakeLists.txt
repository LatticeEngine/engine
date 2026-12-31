lattice_add_tests(RHI DEVICE
    LIBRARIES lattice_asset_tool_core Lattice::RHI
    FILES
        BackendTests.cpp
        BlendTests.cpp
        BufferStatesTests.cpp
        ConstantsTests.cpp
        CreateDeviceTests.cpp
        DepthReadTests.cpp
        DepthTests.cpp
        DispatchTests.cpp
        DrawTests.cpp
        FormatTests.cpp
        FrameTests.cpp
        IndexBufferTests.cpp
        InstanceTests.cpp
        PoolTests.cpp
        QueueTests.cpp
        ReadbackTests.cpp
        RenderTargetTests.cpp
        SampledTextureTests.cpp
        ShaderFileTests.cpp
        ShaderTests.cpp
        ShaderUsesTests.cpp
        StorageBufferTests.cpp
        StorageTextureTests.cpp
        TextureBindingTests.cpp
        TextureDescTests.cpp
)
# Whether the shaders are compiled for Vulkan too: ShaderTests.cpp then checks their files.
if(LATTICE_DXC_SPIRV)
    target_compile_definitions(lattice_rhi_tests PRIVATE LATTICE_HAS_VULKAN_SHADERS)
endif()
