# VulkanRHI: the Vulkan backend of the RHI (ADR-0027, part 2). Windows only for now, and only with the Vulkan SDK.
lattice_add_module(VulkanRHI
    SOURCES
        Private/source/Vulkan/Buffer.cpp
        Private/source/Vulkan/CommandList.cpp
        Private/source/Vulkan/ConstantAllocator.cpp
        Private/source/Vulkan/DescriptorPools.cpp
        Private/source/Vulkan/Device.cpp
        Private/source/Vulkan/Frames.cpp
        Private/source/Vulkan/Functions.cpp
        Private/source/Vulkan/ImageBarrier.cpp
        Private/source/Vulkan/Instance.cpp
        Private/source/Vulkan/LogicalDevice.cpp
        Private/source/Vulkan/MemoryAllocator.cpp
        Private/source/Vulkan/PhysicalDevice.cpp
        Private/source/Vulkan/Pipeline.cpp
        Private/source/Vulkan/PipelineLayout.cpp
        Private/source/Vulkan/Queue.cpp
        Private/source/Vulkan/Sampler.cpp
        Private/source/Vulkan/Surface.cpp
        Private/source/Vulkan/SwapChain.cpp
        Private/source/Vulkan/Texture.cpp
        Private/source/Vulkan/Uploader.cpp
        Private/source/Vulkan/WindowSwapChain.cpp
    HEADERS
        Public/include/Vulkan/Buffer.h
        Public/include/Vulkan/CommandList.h
        Public/include/Vulkan/ConstantAllocator.h
        Public/include/Vulkan/DescriptorPools.h
        Public/include/Vulkan/Device.h
        Public/include/Vulkan/Format.h
        Public/include/Vulkan/Frames.h
        Public/include/Vulkan/Functions.h
        Public/include/Vulkan/Instance.h
        Public/include/Vulkan/LogicalDevice.h
        Public/include/Vulkan/MemoryAllocator.h
        Public/include/Vulkan/PhysicalDevice.h
        Public/include/Vulkan/Pipeline.h
        Public/include/Vulkan/PipelineLayout.h
        Public/include/Vulkan/Queue.h
        Public/include/Vulkan/Readback.h
        Public/include/Vulkan/Surface.h
        Public/include/Vulkan/SwapChain.h
        Public/include/Vulkan/Texture.h
        Public/include/Vulkan/Uploader.h
        Public/include/Vulkan/WindowSwapChain.h
    PUBLIC_DEPS
        Lattice::RHI
    PRIVATE_DEPS
        Lattice::Core
    PUBLIC_DEFINITIONS
        # vulkan.h then declares no function: vulkan-1.dll is loaded when the program runs, never linked.
        VK_NO_PROTOTYPES
        # The part of vulkan.h about windows, which includes <windows.h>.
        VK_USE_PLATFORM_WIN32_KHR
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

# SYSTEM: no warnings from headers that are not ours.
target_include_directories(lattice_vulkanrhi SYSTEM PUBLIC ${LATTICE_VULKAN_INCLUDE_DIR})
