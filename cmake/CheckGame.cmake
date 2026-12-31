# Opens the package of a game in an empty folder and starts it once, before it is given to anyone (ADR-0029, section 10):
#
#     cmake -DPACKAGE=<file.zip> -DPROGRAM=<Game.exe> -DWORK_DIR=<folder> [-DARGUMENTS=<-vulkan>] -P CheckGame.cmake
#
# It must draw, write no error, and return 0.
cmake_minimum_required(VERSION 3.20)
file(REMOVE_RECURSE ${WORK_DIR})
file(ARCHIVE_EXTRACT INPUT ${PACKAGE} DESTINATION ${WORK_DIR})
file(GLOB_RECURSE program ${WORK_DIR}/${PROGRAM})
if(NOT program)
    message(FATAL_ERROR "${PROGRAM} is not in ${PACKAGE}")
endif()
get_filename_component(folder ${program} DIRECTORY)
foreach(dll IN ITEMS msvcp140.dll vcruntime140.dll vcruntime140_1.dll)
    if(NOT EXISTS ${folder}/${dll})
        message(FATAL_ERROR "${dll} is not in ${PACKAGE}: the game would not start without Visual C++")
    endif()
endforeach()

# From another folder than its own: it must find its files by itself. The software drivers of the CI are slow.
execute_process(COMMAND ${program} -check ${ARGUMENTS} WORKING_DIRECTORY ${WORK_DIR} RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET TIMEOUT 180)
if(NOT result EQUAL 0)
    file(GLOB logs ${folder}/log/*.log)
    foreach(log IN LISTS logs)
        file(READ ${log} text)
        message("${text}")
    endforeach()
    message(FATAL_ERROR "The game of ${PACKAGE} does not work: ${result}")
endif()
file(REMOVE_RECURSE ${WORK_DIR})
message(STATUS "The package is ready: ${PACKAGE}")
