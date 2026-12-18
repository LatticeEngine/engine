# The test application.
add_executable(lattice_app main.cpp)
target_link_libraries(lattice_app PRIVATE Lattice::Engine lattice_warnings)
