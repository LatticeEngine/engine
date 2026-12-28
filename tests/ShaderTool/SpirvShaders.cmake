# Compiles one shader with both compilers, and checks what lattice_shader_tool does with its SPIR-V: a
# .vulkan.shader when it reads the same resources as the DXIL, an error and no file at all otherwise
# (ADR-0027, section 6). Run by CTest:
#
#     cmake -DDXC=<dxc.exe> -DDXC_SPIRV=<dxc.exe of the Vulkan SDK> -DTOOL=<lattice_shader_tool.exe>
#           -DWORK_DIR=<folder> -P SpirvShaders.cmake
get_filename_component(dxcDir ${DXC} DIRECTORY)
file(MAKE_DIRECTORY ${WORK_DIR})

# One resource of each letter, but u: a compute shader is the only one that has it.
set(source ${WORK_DIR}/Sample.ps.hlsl)
file(WRITE ${source} "cbuffer Values : register(b1) { float4 tint; };
Texture2D image : register(t3);
SamplerState imageSampler : register(s0);
float4 main(float4 p : SV_Position) : SV_Target { return image.Sample(imageSampler, p.xy) * tint; }
")
set(dxil ${WORK_DIR}/Sample.dxil)
execute_process(COMMAND ${DXC} -HV 2021 -E main -T ps_6_0 -Fo ${dxil} ${source} RESULT_VARIABLE result ERROR_VARIABLE text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "DXC refused the shader of the test: ${text}")
endif()

# compile(<name> <option of DXC> ...): the SPIR-V of the shader, in <name>.spv.
function(compile name)
    execute_process(COMMAND ${DXC_SPIRV} -HV 2021 -E main -T ps_6_0 -spirv -fspv-target-env=vulkan1.3 -fvk-use-dx-layout
            ${ARGN} -Fo ${WORK_DIR}/${name}.spv ${source}
        RESULT_VARIABLE result ERROR_VARIABLE text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: the DXC of Vulkan refused the shader of the test: ${text}")
    endif()
endfunction()

# run(<name> <file given to --spirv> <expected text of the error, empty if it must be accepted>)
function(run name spirv expected)
    set(d3d12 ${WORK_DIR}/${name}.d3d12.shader)
    set(vulkan ${WORK_DIR}/${name}.vulkan.shader)
    file(REMOVE ${d3d12} ${vulkan})
    execute_process(COMMAND ${TOOL} --dxc-dir ${dxcDir} --stage ps --input ${dxil} --output ${d3d12} --source ${source}
            --spirv ${spirv} --spirv-output ${vulkan}
        RESULT_VARIABLE result ERROR_VARIABLE text)
    if(expected STREQUAL "")
        if(NOT result EQUAL 0 OR NOT EXISTS ${d3d12} OR NOT EXISTS ${vulkan})
            message(SEND_ERROR "${name}: refused, it should be accepted: ${text}")
            return()
        endif()
        # Byte 9 is the format: 0 for DXIL, 1 for SPIR-V (RHI/ShaderFile.h).
        file(READ ${d3d12} d3d12Format OFFSET 9 LIMIT 1 HEX)
        file(READ ${vulkan} vulkanFormat OFFSET 9 LIMIT 1 HEX)
        if(NOT d3d12Format STREQUAL "00" OR NOT vulkanFormat STREQUAL "01")
            message(SEND_ERROR "${name}: the formats are ${d3d12Format} and ${vulkanFormat}, 00 and 01 are expected")
        endif()
        # The bytecode is at the end, unchanged: the whole SPIR-V must be there.
        file(SIZE ${spirv} spirvSize)
        file(SIZE ${vulkan} vulkanSize)
        math(EXPR start "${vulkanSize} - ${spirvSize}")
        file(READ ${vulkan} written OFFSET ${start} HEX)
        file(READ ${spirv} compiled HEX)
        if(NOT written STREQUAL compiled)
            message(SEND_ERROR "${name}: the bytecode of the .vulkan.shader is not the SPIR-V")
        endif()
        return()
    endif()
    string(FIND "${text}" "${expected}" position)
    if(result EQUAL 0 OR EXISTS ${d3d12} OR EXISTS ${vulkan})
        message(SEND_ERROR "${name}: accepted, or it left a file; it should be refused")
    elseif(position EQUAL -1)
        message(SEND_ERROR "${name}: the error does not say \"${expected}\": ${text}")
    endif()
endfunction()

compile(Valid -fvk-b-shift 0 0 -fvk-t-shift 8 0 -fvk-s-shift 32 0 -fvk-u-shift 40 0)
run(Valid ${WORK_DIR}/Valid.spv "")

# Wrong shifts: the shader would read another resource, and nobody would say so.
compile(WrongShift -fvk-b-shift 0 0 -fvk-t-shift 16 0 -fvk-s-shift 32 0 -fvk-u-shift 40 0)
run(WrongShift ${WORK_DIR}/WrongShift.spv "Sample.ps.hlsl: error: image (t3) should be at binding 11 in the SPIR-V, and is not there")

run(NotSpirv ${dxil} "Sample.dxil: error: is not SPIR-V")
run(Missing ${WORK_DIR}/Nothing.spv "Nothing.spv: error: could not read the compiled shader")

# One option without the other.
execute_process(COMMAND ${TOOL} --dxc-dir ${dxcDir} --stage ps --input ${dxil} --output ${WORK_DIR}/Alone.shader --spirv ${WORK_DIR}/Valid.spv
    RESULT_VARIABLE result ERROR_VARIABLE text)
if(result EQUAL 0 OR NOT text MATCHES "--spirv and --spirv-output go together")
    message(SEND_ERROR "Alone: --spirv without --spirv-output should be refused: ${text}")
endif()
