# RHI: the Render Hardware Interface (ADR-0016): handles and their pools, the abstract device,
# createDevice, loadShader (ADR-0017), the .shader container (ADR-0018).
lattice_add_module(RHI
    SOURCES
        Private/source/RHI/Backend.cpp
        Private/source/RHI/Buffer.cpp
        Private/source/RHI/BufferStates.cpp
        Private/source/RHI/CreateDevice.cpp
        Private/source/RHI/Pipeline.cpp
        Private/source/RHI/Sampler.cpp
        Private/source/RHI/Shader.cpp
        Private/source/RHI/ShaderFile.cpp
        Private/source/RHI/ShaderUses.cpp
        Private/source/RHI/Texture.cpp
    HEADERS
        Public/include/RHI/Backend.h
        Public/include/RHI/Buffer.h
        Public/include/RHI/BufferStates.h
        Public/include/RHI/Handle.h
        Public/include/RHI/Pool.h
        Public/include/RHI/Device.h
        Public/include/RHI/CreateDevice.h
        Public/include/RHI/SwapChain.h
        Public/include/RHI/CommandList.h
        Public/include/RHI/Shader.h
        Public/include/RHI/ShaderFile.h
        Public/include/RHI/ShaderUses.h
        Public/include/RHI/Format.h
        Public/include/RHI/Texture.h
        Public/include/RHI/Readback.h
        Public/include/RHI/Sampler.h
        Public/include/RHI/Pipeline.h
    # Core is public: CommandList.h takes a math::Vec4 colour.
    PUBLIC_DEPS
        Lattice::Core
        Lattice::Platform
)

# createDevice is the only code that knows the backends: RHI links them privately, and each one
# defines LATTICE_RHI_<NAME> so that CreateDevice.cpp compiles its case (ADR-0016, section 5).
# The backends depend on RHI in turn: CMake allows this cycle between static libraries.
if(WIN32)
    target_link_libraries(lattice_rhi PRIVATE Lattice::D3D12RHI)
    target_compile_definitions(lattice_rhi PRIVATE LATTICE_RHI_D3D12)
endif()
# The same condition as in Runtime/CMakeLists.txt: without the Vulkan SDK, there is no VulkanRHI module.
if(WIN32 AND LATTICE_VULKAN_INCLUDE_DIR)
    target_link_libraries(lattice_rhi PRIVATE Lattice::VulkanRHI)
    target_compile_definitions(lattice_rhi PRIVATE LATTICE_RHI_VULKAN)
endif()
