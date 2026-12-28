# One folder per module, in dependency order (ADR-0014, section 3).
add_subdirectory(Core)
add_subdirectory(Geometry)
add_subdirectory(Image)
add_subdirectory(Scene)
add_subdirectory(Platform)
add_subdirectory(RHI)
add_subdirectory(Renderer)
# RHI backends: each one only where its API exists (ADR-0016, section 4).
if(WIN32)
    add_subdirectory(D3D12RHI)
endif()
add_subdirectory(Asset)
add_subdirectory(Engine)
