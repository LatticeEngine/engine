# Compiles surfaces that must fail, and checks where the error comes from and what it says (ADR-0021,
# section 5). Run by CTest:
#
#     cmake -DDXC=<dxc.exe> -DTOOL=<lattice_shader_tool.exe> -DWORK_DIR=<folder>
#           -DENGINE_DIR=<src/Runtime/Renderer/Shaders> -P RefusedSurfaces.cmake
get_filename_component(dxcDir ${DXC} DIRECTORY)
file(MAKE_DIRECTORY ${WORK_DIR})

# run(<name> <expected text of the error, empty if the surface must be accepted> <HLSL>)
# The same steps as lattice_add_surfaces.
function(run name expected hlsl)
    set(source ${WORK_DIR}/${name}.surface.hlsl)
    set(wrapper ${WORK_DIR}/${name}.surface.ps.hlsl)
    set(dxil ${WORK_DIR}/${name}.dxil)
    set(output ${WORK_DIR}/${name}.shader)
    file(REMOVE ${dxil} ${output})
    file(WRITE ${source} "${hlsl}")
    file(WRITE ${wrapper} "#include \"SurfaceBefore.hlsli\"\n#include \"${source}\"\n#include \"SurfaceAfter.hlsli\"\n")
    execute_process(COMMAND ${DXC} -HV 2021 -WX -Zpc -E main -T ps_6_0 -I ${ENGINE_DIR} -Fo ${dxil} ${wrapper}
        RESULT_VARIABLE result OUTPUT_VARIABLE text ERROR_VARIABLE text)
    if(result EQUAL 0)
        execute_process(COMMAND ${TOOL} --dxc-dir ${dxcDir} --stage ps --kind surface
                --input ${dxil} --output ${output} --source ${source}
            RESULT_VARIABLE result ERROR_VARIABLE text)
    endif()
    if(expected STREQUAL "")
        if(NOT result EQUAL 0 OR NOT EXISTS ${output})
            message(SEND_ERROR "${name}: refused, it should be accepted: ${text}")
        endif()
        return()
    endif()
    string(REPLACE "\\" "/" text "${text}")
    string(FIND "${text}" "${expected}" position)
    if(result EQUAL 0 OR EXISTS ${output})
        message(SEND_ERROR "${name}: accepted, it should be refused")
    elseif(position EQUAL -1)
        message(SEND_ERROR "${name}: the error does not say \"${expected}\": ${text}")
    endif()
endfunction()

set(surface "Surface surface(SurfaceInput input) { Surface r = defaultSurface(input);")
set(end "return r; }")
set(values "cbuffer Material : register(b3) { float3 v; };")
set(sampler "SamplerState s : register(s0);")

# The controls: nothing at all, then the last slot of each kind.
run(Empty "" "${surface} ${end}")
run(LastSlots "" "${values} Texture2D t : register(t7); SamplerState s : register(s3); ${surface} r.baseColor = v * t.Sample(s, input.uv).rgb; ${end}")

# The slots of the engine.
set(kept "kept for the engine")
# b0 to b2 are read by every surface, for the lighting and the side that is seen: the compiler sees the conflict before the tool.
run(Constants0 "resource Mine at register 0 overlaps with resource LatticeFrame" "cbuffer Mine : register(b0) { float3 v; }; ${surface} r.baseColor = v; ${end}")
run(Constants1 "resource Mine at register 1 overlaps with resource LatticeObject" "cbuffer Mine : register(b1) { float3 v; }; ${surface} r.baseColor = v; ${end}")
run(Constants2 "resource Mine at register 2 overlaps with resource LatticeLocalLights" "cbuffer Mine : register(b2) { float3 v; }; ${surface} r.baseColor = v; ${end}")
foreach(slot 4 7)
    run(Constants${slot} "Mine uses b${slot}, ${kept}" "cbuffer Mine : register(b${slot}) { float3 v; }; ${surface} r.baseColor = v; ${end}")
endforeach()
run(Texture20 "t uses t20, ${kept}" "Texture2D t : register(t20); ${sampler} ${surface} r.baseColor = t.Sample(s, input.uv).rgb; ${end}")
run(Sampler7 "s uses s7, ${kept}" "Texture2D t : register(t0); SamplerState s : register(s7); ${surface} r.baseColor = t.Sample(s, input.uv).rgb; ${end}")
# t12 and s4 are read by every surface, for the sky.
run(Texture12 "resource LatticeSkyCube at register 12 overlaps with resource t" "Texture2D t : register(t12); ${sampler} ${surface} r.baseColor = t.Sample(s, input.uv).rgb; ${end}")
run(Sampler4 "resource LatticeSkySampler at register 4 overlaps with resource s" "Texture2D t : register(t0); SamplerState s : register(s4); ${surface} r.baseColor = t.Sample(s, input.uv).rgb; ${end}")
run(MaterialElsewhere "Material uses b5, ${kept}" "cbuffer Material : register(b5) { float3 v; }; ${surface} r.baseColor = v; ${end}")
run(Globals "Globals uses b" "float3 v; ${surface} r.baseColor = v; ${end}")

# A buffer is never for a surface, even in a texture slot.
run(Buffer0 "b is a StructuredBuffer: a surface has only" "StructuredBuffer<float4> b : register(t0); ${surface} r.baseColor = b[0].rgb; ${end}")
run(Cube0 "c is a TextureCube: a surface has only" "TextureCube c : register(t0); ${sampler} ${surface} r.baseColor = c.Sample(s, input.normal).rgb; ${end}")
run(EngineCube "" "TextureCube LatticeCube : register(t20); ${sampler} ${surface} r.baseColor = LatticeCube.Sample(s, input.normal).rgb; ${end}")
run(EngineBuffer "" "StructuredBuffer<float4> LatticeList : register(t20); ${surface} r.baseColor = LatticeList[0].rgb; ${end}")
run(Integers "t is a texture of integers: a surface reads only" "Texture2D<uint> t : register(t0); ${surface} r.baseColor = t[uint2(0, 0)]; ${end}")
run(Storage0 "b uses u0: only a compute shader can write" "RWStructuredBuffer<float3> b : register(u0); ${surface} b[0] = 1.0; ${end}")

# The values: under one name, of the types a material can set.
run(WrongName "the cbuffer of a surface must be named Material" "cbuffer Mine : register(b3) { float3 v; }; ${surface} r.baseColor = v; ${end}")
run(WrongType "m, in cbuffer Material" "cbuffer Material : register(b3) { float4x4 m; }; ${surface} r.baseColor = m[0].xyz; ${end}")

# An error in the code of a surface names its file and its line, not the file made from it.
run(Mistake "Mistake.surface.hlsl:3:" "// one\n// two\n${surface} r.baseColour = 1.0; ${end}\n")
run(Forgotten "surface" "// no surface function\n")
