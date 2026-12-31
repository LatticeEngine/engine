lattice_add_tests(Logging
    LIBRARIES Lattice::Core
    FILES
        FileSinkTests.cpp
        LogFileTests.cpp
        LogHistoryTests.cpp
        LoggerTests.cpp
)
