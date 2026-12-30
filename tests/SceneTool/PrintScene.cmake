# Runs lattice_scene_tool as Git does, and checks what it prints (ADR-0029, section 5). Run by CTest:
#
#     cmake -DTOOL=<lattice_scene_tool.exe> -DSCENE=<Lamp.lscene> -DWORK_DIR=<folder> -P PrintScene.cmake
cmake_minimum_required(VERSION 3.20)
file(REMOVE_RECURSE ${WORK_DIR})
file(MAKE_DIRECTORY ${WORK_DIR})

# run(<name> <expected exit code> <expected part of the output> <expected part of the error> <arguments> ...)
function(run name code output error)
    execute_process(COMMAND ${TOOL} ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE printed ERROR_VARIABLE said)
    if(NOT result EQUAL code)
        message(SEND_ERROR "${name}: exit code ${result} and not ${code}: ${said}")
    endif()
    foreach(kind "output;printed" "error;said")
        list(GET kind 0 expected)
        list(GET kind 1 actual)
        string(FIND "${${actual}}" "${${expected}}" position)
        if(position EQUAL -1 OR ("${${expected}}" STREQUAL "" AND NOT "${${actual}}" STREQUAL ""))
            message(SEND_ERROR "${name}: the ${expected} is \"${${actual}}\" and not \"${${expected}}\"")
        endif()
    endforeach()
endfunction()

# A file written by the first version of the layout: it must stay readable.
run(Lamp 0 "node 00000000000004d2 \"lamp\"\n\tLight\n\t\tintensity: 800\n" "" ${SCENE})
file(COPY ${SCENE} DESTINATION "${WORK_DIR}/a folder")
run(FolderWithASpace 0 "intensity: 800" "" "${WORK_DIR}/a folder/Lamp.lscene")

run(NoFile 1 "" "usage: lattice_scene_tool")
run(Missing 1 "" "Missing.lscene" ${WORK_DIR}/Missing.lscene)
file(WRITE ${WORK_DIR}/Damaged.lscene "not a scene")
run(Damaged 1 "" "is not a scene file" ${WORK_DIR}/Damaged.lscene)
