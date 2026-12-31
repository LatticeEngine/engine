# Core: asserts, singleton, logging, math, memory ranges, time, reading and writing bytes, text. Depends on nothing (ADR-0014).
lattice_add_module(Core
    SOURCES
        Private/source/IO/File.cpp
        Private/source/Logging/LogFile.cpp
        Private/source/Logging/LogHistory.cpp
        Private/source/Logging/Logger.cpp
        Private/source/Logging/Sink/ConsoleSink.cpp
        Private/source/Logging/Sink/FileSink.cpp
        Private/source/Logging/Sink/HistorySink.cpp
        Private/source/Memory/RangeAllocator.cpp
        Private/source/Text/Utf8.cpp
        Private/source/Time/Clock.cpp
        Private/source/Time/FixedStepper.cpp
    HEADERS
        Public/include/LatticeAssert.h
        Public/include/LatticeSingleton.h
        Public/include/LatticeSingletonImpl.h
        Public/include/IO/ByteReader.h
        Public/include/IO/ByteWriter.h
        Public/include/IO/File.h
        Public/include/Memory/RangeAllocator.h
        Public/include/Text/Utf8.h
        Public/include/Time/Clock.h
        Public/include/Time/FixedStepper.h
        Public/include/Time/Time.h
        Public/include/Logging/Category.h
        Public/include/Logging/Level.h
        Public/include/Logging/LogFile.h
        Public/include/Logging/LogHistory.h
        Public/include/Logging/Logger.h
        Public/include/Logging/Sink/ConsoleSink.h
        Public/include/Logging/Sink/FileSink.h
        Public/include/Logging/Sink/HistorySink.h
        Public/include/Logging/Sink/Sink.h
        Public/include/Math/Color.h
        Public/include/Math/MathsGeneral.h
        Public/include/Math/Matrix.h
        Public/include/Math/Quaternion.h
        Public/include/Math/Vector.h
)

# Public: every module that links to Core sees it.
target_compile_definitions(lattice_core PUBLIC
    $<$<CONFIG:Debug>:LATTICE_DEBUG>
)
