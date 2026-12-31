# Installs the files that the scenes of a game use (ADR-0029, section 10). Included by the install code of lattice_add_game, which sets:
#   tool     lattice_scene_tool.exe
#   assets   the folder of all the assets
#   scene    the first scene, in it
execute_process(COMMAND "${tool}" --assets "${assets}" "${scene}" RESULT_VARIABLE result OUTPUT_VARIABLE files ERROR_VARIABLE said
    ENCODING UTF-8)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The assets of ${scene} cannot be listed: ${said}")
endif()
string(REPLACE "\r" "" files "${files}")
string(REPLACE "\n" ";" files "${files}")
foreach(file IN LISTS files)
    if(NOT file STREQUAL "")
        get_filename_component(folder "assets/${file}" DIRECTORY)
        file(INSTALL "${assets}/${file}" DESTINATION "${CMAKE_INSTALL_PREFIX}/${folder}")
    endif()
endforeach()
