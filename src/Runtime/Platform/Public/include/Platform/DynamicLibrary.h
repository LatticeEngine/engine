#pragma once

/// @file
/// DynamicLibrary: a DLL loaded while the program runs (ADR-0029, section 9).

#include <filesystem>
#include <optional>
#include <type_traits>

namespace lattice::platform {
	/// A DLL opened by the program, closed when this object is destroyed.
	///
	/// Its functions and its variables disappear with it: nothing that comes from it can be used after. Windows also locks its
	/// file while it is open.
	class DynamicLibrary {
	public:
		/// Opens a DLL, whose code runs at once: only one that the user trusts.
		/// @param file its full path. What it needs is only looked for in its folder and in the ones of the system.
		/// @return Nothing if it cannot be opened, or if the path is not a full one: the reason is in the log.
		[[nodiscard]] static std::optional<DynamicLibrary> load(const std::filesystem::path& file);

		/// Closes the DLL.
		~DynamicLibrary();

		DynamicLibrary(const DynamicLibrary&) = delete;
		DynamicLibrary& operator=(const DynamicLibrary&) = delete;
		/// other no longer has a DLL.
		DynamicLibrary(DynamicLibrary&& other) noexcept;
		/// Closes the one it had. other no longer has a DLL.
		DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;

		/// A function of the DLL, or nullptr if there is none with this name.
		///
		/// ```cpp
		/// auto* add = library->function<int(int, int)>("add");
		/// ```
		/// @tparam F what it takes and returns. Nothing can check it: a wrong one breaks the program.
		/// @param name declared extern "C" in the DLL.
		template<typename F>
		[[nodiscard]] F* function(const char* name) const noexcept
		{
			static_assert(std::is_function_v<F>, "DynamicLibrary::function: F must be a function, such as int(float)");
			return reinterpret_cast<F*>(address(name));
		}

	private:
		// A function of any type: function() gives it its own.
		using AnyFunction = void (*)();

		explicit DynamicLibrary(void* handle) noexcept : _handle(handle) {}
		[[nodiscard]] AnyFunction address(const char* name) const noexcept;

		void* _handle = nullptr;	// HMODULE of Windows; null when moved from
	};
}
