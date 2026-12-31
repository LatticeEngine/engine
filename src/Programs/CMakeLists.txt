# Tools built with the engine and run by the build, like Unreal's Engine/Source/Programs.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${LATTICE_BIN_DIR}/tools)

# lattice_shader_tool reads DXC's reflection through dxcompiler.dll (ADR-0018, section 4).
if(WIN32)
    add_subdirectory(ShaderTool)
endif()

# lattice_asset_tool turns models into .lmotif files (ADR-0026).
add_subdirectory(AssetTool)

# lattice_scene_tool shows a .lscene file as text (ADR-0029).
add_subdirectory(SceneTool)
