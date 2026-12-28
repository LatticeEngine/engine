# Runs lattice_asset_tool as the build does, and checks what it says and the files it leaves (ADR-0026,
# section 2). Run by CTest:
#
#     cmake -DTOOL=<lattice_asset_tool.exe> -DMODELS_DIR=<tests/Motifs> -DWORK_DIR=<folder> -P RefusedModels.cmake
cmake_minimum_required(VERSION 3.20)
file(REMOVE_RECURSE ${WORK_DIR})
file(MAKE_DIRECTORY "${WORK_DIR}/a folder")
set(output ${WORK_DIR}/Out.motif)

# run(<name> <expected text of the error, empty if it must be accepted> <arguments> ...)
function(run name expected)
    file(REMOVE ${output})
    execute_process(COMMAND ${TOOL} ${ARGN} RESULT_VARIABLE result ERROR_VARIABLE text)
    string(REPLACE "\\" "/" text "${text}")
    if(expected STREQUAL "")
        if(NOT result EQUAL 0 OR NOT EXISTS ${output} OR NOT text STREQUAL "")
            message(SEND_ERROR "${name}: it should be accepted without a word: ${text}")
        endif()
        return()
    endif()
    string(FIND "${text}" "${expected}" position)
    if(NOT result EQUAL 1 OR EXISTS ${output})
        message(SEND_ERROR "${name}: it should be refused (${result})")
    elseif(position EQUAL -1)
        message(SEND_ERROR "${name}: the error does not say \"${expected}\": ${text}")
    endif()
endfunction()

# The control, from a folder with a space: the list for the build has the model, its .bin and its image.
file(COPY ${MODELS_DIR}/Car.gltf ${MODELS_DIR}/Car.bin ${MODELS_DIR}/Paint.png DESTINATION "${WORK_DIR}/a folder")
set(car "${WORK_DIR}/a folder/Car.gltf")
run(Car "" --input ${car} --output ${output} --depfile ${WORK_DIR}/Car.d --scale 0.5)
file(READ ${WORK_DIR}/Car.d list)
foreach(expected "Out.motif:" "a\\ folder/Car.gltf" "a\\ folder/Car.bin" "a\\ folder/Paint.png")
    string(FIND "${list}" "${expected}" position)
    if(position EQUAL -1)
        message(SEND_ERROR "the list of files does not have ${expected}: ${list}")
    endif()
endforeach()

# An option without a value, between two that have one.
run(FlipGreen "" --input ${car} --flip-green --output ${output})

# The error names the model.
file(WRITE "${WORK_DIR}/a folder/Paint.png" "not an image")
run(DamagedImage "a folder/Car.gltf: error: image \"Paint.png\" cannot be read" --input ${car} --output ${output})
file(REMOVE "${WORK_DIR}/a folder/Paint.png")
run(MissingImage "a folder/Car.gltf: error: image \"Paint.png\": the file does not exist" --input ${car} --output ${output})
file(REMOVE "${WORK_DIR}/a folder/Car.bin")
run(MissingBin "a folder/Car.gltf: error: its data file Car.bin: the file does not exist" --input ${car} --output ${output})
file(WRITE ${WORK_DIR}/Damaged.gltf "{ \"asset\": ")
run(Damaged "Damaged.gltf: error: " --input ${WORK_DIR}/Damaged.gltf --output ${output})
file(WRITE ${WORK_DIR}/Model.blend "")
run(OtherFormat "reads .gltf and .glb files" --input ${WORK_DIR}/Model.blend --output ${output})

set(panel ${MODELS_DIR}/Centimetres.gltf)
run(ScaleZero "--scale is" --input ${panel} --output ${output} --scale 0)
run(ScaleText "--scale is" --input ${panel} --output ${output} --scale 1cm)
run(UnknownOption "unknown option --size" --input ${panel} --output ${output} --size 2)
run(NoValue "--output has no value" --input ${panel} --output)
run(NoOutput "are needed" --input ${panel})
