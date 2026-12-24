# Compiles shaders the engine cannot bind, and checks that lattice_shader_tool refuses each one with
# the right message, and writes no .shader (ADR-0018, section 4; ADR-0020, section 8; ADR-0021,
# section 6). Run by CTest:
#
#     cmake -DDXC=<dxc.exe> -DTOOL=<lattice_shader_tool.exe> -DWORK_DIR=<folder> -P RefusedShaders.cmake
get_filename_component(dxcDir ${DXC} DIRECTORY)
file(MAKE_DIRECTORY ${WORK_DIR})
set(failures 0)

# run(<name> <expected text of the error, empty if the shader must be accepted> <HLSL>)
function(run name expected hlsl)
    set(source ${WORK_DIR}/${name}.ps.hlsl)
    set(dxil ${WORK_DIR}/${name}.dxil)
    set(output ${WORK_DIR}/${name}.shader)
    file(REMOVE ${dxil} ${output})
    file(WRITE ${source} "${hlsl}")
    execute_process(COMMAND ${DXC} -HV 2021 -E main -T ps_6_0 -Fo ${dxil} ${source}
        RESULT_VARIABLE result OUTPUT_VARIABLE text ERROR_VARIABLE text)
    if(NOT result EQUAL 0)
        message(SEND_ERROR "${name}: DXC refused the shader of the test: ${text}")
        return()
    endif()
    execute_process(COMMAND ${TOOL} --dxc-dir ${dxcDir} --stage ps --input ${dxil} --output ${output} --source ${source}
        RESULT_VARIABLE result ERROR_VARIABLE text)
    if(expected STREQUAL "")
        if(NOT result EQUAL 0 OR NOT EXISTS ${output})
            message(SEND_ERROR "${name}: refused, it should be accepted: ${text}")
        endif()
        return()
    endif()
    string(FIND "${text}" "${expected}" position)
    if(result EQUAL 0 OR EXISTS ${output})
        message(SEND_ERROR "${name}: accepted, it should be refused")
    elseif(position EQUAL -1)
        message(SEND_ERROR "${name}: the error does not say \"${expected}\": ${text}")
    endif()
endfunction()

set(main "float4 main(float4 p : SV_Position) : SV_Target")
set(sampler "SamplerState s : register(s0);")

# The control: the same kind of shader, valid.
run(Valid "" "Texture2D t : register(t15); ${sampler} ${main} { return t.Sample(s, p.xy); }")

run(MaterialValues "" "cbuffer Material : register(b3) { float a; float2 b; float3 c; float4 d; }; ${main} { return d * a + float4(b, c.xy); }")
run(TextureSlot "t uses t16, the last slot is t15" "Texture2D t : register(t16); ${sampler} ${main} { return t.Sample(s, p.xy); }")
run(SamplerSlot "s uses s8, the last slot is s7" "Texture2D t : register(t0); SamplerState s : register(s8); ${main} { return t.Sample(s, p.xy); }")
run(ConstantSlot "c uses b8, the last slot is b7" "cbuffer c : register(b8) { float4 v; }; ${main} { return v; }")
run(Space "register space 1" "Texture2D t : register(t0, space1); ${sampler} ${main} { return t.Sample(s, p.xy); }")
run(TextureArray "array of resources" "Texture2D t[4] : register(t0); ${sampler} ${main} { return t[1].Sample(s, p.xy) + t[2].Sample(s, p.xy); }")
run(Cube "uses t: the engine binds only" "TextureCube t : register(t0); ${sampler} ${main} { return t.Sample(s, p.xyz); }")
run(Volume "uses t: the engine binds only" "Texture3D t : register(t0); ${sampler} ${main} { return t.Sample(s, p.xyz); }")
run(Texture2DArray "uses t: the engine binds only" "Texture2DArray t : register(t0); ${sampler} ${main} { return t.Sample(s, p.xyz); }")
run(Integers "uses t: the engine binds only" "Texture2D<uint4> t : register(t0); ${main} { return t.Load(int3(p.xy, 0)); }")
run(TypedBuffer "uses t: the engine binds only" "Buffer<float4> t : register(t0); ${main} { return t.Load(int(p.x)); }")
run(Uav "uses u: the engine binds only" "RWTexture2D<float4> u : register(u0); ${main} { u[uint2(p.xy)] = p; return p; }")
run(Comparison "uses c: the engine binds only" "Texture2D t : register(t0); SamplerComparisonState c : register(s0); ${main} { return t.SampleCmp(c, p.xy, 0.5); }")

# The values of a material are set by name: only float to float4. Other buffers take any type.
set(refused "in cbuffer Material, must be a float, float2, float3 or float4")
run(MaterialMatrix "m, ${refused}" "cbuffer Material : register(b3) { float4x4 m; }; ${main} { return mul(m, p); }")
run(MaterialInteger "i, ${refused}" "cbuffer Material : register(b3) { float a; int i; }; ${main} { return p * i * a; }")
run(MaterialBool "b, ${refused}" "cbuffer Material : register(b3) { bool b; }; ${main} { return b ? p : 0; }")
run(MaterialArray "a, ${refused}" "cbuffer Material : register(b3) { float4 a[2]; }; ${main} { return a[1]; }")
run(MaterialStruct "s, ${refused}" "struct S { float x; }; cbuffer Material : register(b3) { S s; }; ${main} { return s.x; }")
run(MaterialUnread "i, ${refused}" "cbuffer Material : register(b3) { float a; int i; }; ${main} { return a; }")
run(OtherBufferMatrix "" "cbuffer Object : register(b1) { float4x4 m; int i; }; ${main} { return mul(m, p) * i; }")
