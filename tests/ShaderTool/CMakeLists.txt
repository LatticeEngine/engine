lattice_add_tests(ShaderTool
    LIBRARIES lattice_shader_tool_core
    FILES
        SpirvTests.cpp
)

# The shaders lattice_shader_tool must refuse, and why (ADR-0018, section 4; ADR-0020, section 8).
if(LATTICE_DXC)
    add_test(NAME ShaderTool.RefusesWhatTheEngineCannotBind
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/ShaderTool/$<CONFIG>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/RefusedShaders.cmake)
    # The same for surfaces: the slots of the engine, and where errors are shown (ADR-0021, section 5).
    add_test(NAME ShaderTool.RefusesWrongSurfaces
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SurfaceTool/$<CONFIG>
                -DENGINE_DIR=${PROJECT_SOURCE_DIR}/src/Runtime/Renderer/Shaders
                -P ${CMAKE_CURRENT_SOURCE_DIR}/RefusedSurfaces.cmake)
endif()

# The .shader files of Vulkan, and the SPIR-V the tool refuses (ADR-0027, section 6).
if(LATTICE_DXC AND LATTICE_DXC_SPIRV)
    add_test(NAME ShaderTool.ChecksTheSpirv
        COMMAND ${CMAKE_COMMAND} -DDXC=${LATTICE_DXC} -DDXC_SPIRV=${LATTICE_DXC_SPIRV}
                -DTOOL=$<TARGET_FILE:lattice_shader_tool>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/SpirvTool/$<CONFIG>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/SpirvShaders.cmake)
endif()
foreach(test IN ITEMS ShaderTool.RefusesWhatTheEngineCannotBind ShaderTool.RefusesWrongSurfaces ShaderTool.ChecksTheSpirv)
    if(TEST ${test})
        set_tests_properties(${test} PROPERTIES LABELS Tools)
    endif()
endforeach()
