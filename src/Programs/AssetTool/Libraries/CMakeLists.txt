# The libraries of lattice_asset_tool, without our warnings. No other program links them: a game ships none
# of this.
add_library(lattice_asset_tool_libraries STATIC
    Cgltf.c
    ${PROJECT_SOURCE_DIR}/third_party/bc7enc/bc7enc.cpp
    ${PROJECT_SOURCE_DIR}/third_party/bc7enc/rgbcx.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mikktspace/mikktspace.c
    ${PROJECT_SOURCE_DIR}/third_party/ufbx/ufbx.c
)
target_include_directories(lattice_asset_tool_libraries SYSTEM PUBLIC
    ${PROJECT_SOURCE_DIR}/third_party/bc7enc
    ${PROJECT_SOURCE_DIR}/third_party/cgltf
    ${PROJECT_SOURCE_DIR}/third_party/mikktspace
    ${PROJECT_SOURCE_DIR}/third_party/ufbx
)
if(MSVC)
    target_compile_options(lattice_asset_tool_libraries PRIVATE /W0)
    target_compile_definitions(lattice_asset_tool_libraries PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(lattice_asset_tool_libraries PRIVATE -w)
endif()

# Optimized in Debug too: compressing the images of a model would take minutes. These flags are those of a
# folder, which is why the libraries have their own.
if(MSVC)
    set(CMAKE_C_FLAGS_DEBUG "/Zi /O2 /Ob2")
    set(CMAKE_CXX_FLAGS_DEBUG "/Zi /O2 /Ob2")
else()
    set(CMAKE_C_FLAGS_DEBUG "-g -O2")
    set(CMAKE_CXX_FLAGS_DEBUG "-g -O2")
endif()
target_compile_definitions(lattice_asset_tool_libraries PRIVATE NDEBUG)

set_target_properties(lattice_asset_tool_libraries PROPERTIES FOLDER Programs)
