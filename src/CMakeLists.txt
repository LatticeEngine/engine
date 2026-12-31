# ---- Engine modules (ADR-0014) ----------------------------------------------
add_subdirectory(Runtime)
if(WIN32)
    add_subdirectory(Dll)
endif()

# ---- Programs: tools the build runs -----------------------------------------
add_subdirectory(Programs)

# ---- Sandbox application ----------------------------------------------------
add_subdirectory(Sandbox)

# ---- Editor: after the sandbox, whose scene it opens ------------------------
add_subdirectory(Editor)
