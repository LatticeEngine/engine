#include "Platform/DynamicLibrary.h"

#include <utility>

#include "Logging/Logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace lattice::platform {
	std::optional<DynamicLibrary> DynamicLibrary::load(const std::filesystem::path& file)
	{
		if (!file.is_absolute())
		{
			LATTICE_LOG_ERROR(Core, "A DLL needs a full path");
			return std::nullopt;
		}

		// Only looks for what the DLL needs in its own folder and in the system's.
		const DWORD options = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
		const HMODULE module = LoadLibraryExW(file.c_str(), nullptr, options);
		if (module == nullptr)
		{
			LATTICE_LOG_ERROR(Core, "Cannot load a DLL: Windows error {}", GetLastError());
			return std::nullopt;
		}
		return DynamicLibrary(module);		// this object now owns it
	}

	DynamicLibrary::~DynamicLibrary()
	{
		if (_handle != nullptr)		// null once it was moved
			FreeLibrary(static_cast<HMODULE>(_handle));
	}

	DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept
		: _handle(std::exchange(other._handle, nullptr))
	{
	}

	DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept
	{
		if (this != &other)		// a = std::move(a) changes nothing
		{
			if (_handle != nullptr)
				FreeLibrary(static_cast<HMODULE>(_handle));
			_handle = std::exchange(other._handle, nullptr);
		}
		return *this;
	}

	DynamicLibrary::AnyFunction DynamicLibrary::address(const char* name) const noexcept
	{
		if (_handle == nullptr)
			return nullptr;
		return reinterpret_cast<AnyFunction>(GetProcAddress(static_cast<HMODULE>(_handle), name));
	}
}
