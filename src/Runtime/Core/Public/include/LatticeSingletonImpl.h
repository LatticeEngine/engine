#pragma once

/// @file
/// The body of Singleton::getInstance(). Only for the .cpp of a singleton, never for a header: each DLL that compiled it would have its
/// own instance.
///
/// ```cpp
/// // Logger.cpp, outside of any namespace
/// template class lattice::Singleton<lattice::logging::Logger>;
/// ```

#include "LatticeSingleton.h"

namespace lattice {
    template <typename T>
    T& Singleton<T>::getInstance()
    {
        static T instance;
        return instance;
    }
}
