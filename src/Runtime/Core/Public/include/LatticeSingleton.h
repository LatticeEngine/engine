#pragma once

/// @file
/// Singleton: one instance of a class for the whole program.

namespace lattice {
    /// Base class that gives `T` a single instance, created on first use.
    ///
    /// `T` derives from `Singleton<T>`, makes its constructor private and declares
    /// `friend class Singleton<T>;`. The instance is a function-local static: its creation is
    /// thread-safe, and it is destroyed at the end of the program.
    ///
    /// The program and its DLLs share the same instance (ADR-0029, section 9): only one .cpp compiles getInstance() for T, see
    /// LatticeSingletonImpl.h. Without it, the linker does not find getInstance().
    ///
    /// ```cpp
    /// class Logger : public Singleton<Logger> {
    ///     friend class Singleton<Logger>;
    ///     Logger();
    /// };
    /// Logger& logger = Logger::getInstance();
    /// ```
    template <typename T>
    class Singleton
    {
    public:
        /// The instance, created on the first call.
        static T& getInstance();

        Singleton(const Singleton&) = delete;
        Singleton& operator=(const Singleton&) = delete;

    protected:
        Singleton() = default;
        ~Singleton() = default;
    };
}
