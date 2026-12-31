#pragma once

/// @file
/// Window: the platform window, created by Window::create (ADR-0013, section 3).

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "Platform/Cursor.h"

namespace lattice::platform {
	/// What Window::create needs.
	struct WindowDesc 
	{
		std::string title = "Lattice";	///< text of the title bar
		std::uint32_t width = 1280;	///< client area, physical pixels
		std::uint32_t height = 720;	///< client area, physical pixels
		bool resizable = true;		///< the user can resize and maximise it
		bool visible = true;		///< false for a hidden window (tests)
	};

	/// The OS handles of a window, for the RHI to create its swap chain. void*: no <windows.h> here.
	struct NativeWindowHandle
	{
		void* hwnd = nullptr;		///< HWND
		void* hinstance = nullptr;	///< HINSTANCE
	};

	/// A window of the operating system. Abstract: create() returns the implementation of the
	/// platform (Win32 for now). Neither copyable nor movable.
	/// Its events come from pumpEvents().
	class Window
	{
	public:
		/// Creates and shows (unless desc.visible is false) a window.
		static std::unique_ptr<Window> create(const WindowDesc& desc);

		Window(const Window&) = delete;
		Window& operator=(const Window&) = delete;
		Window(Window&&) = delete;
		Window& operator=(Window&&) = delete;

		virtual ~Window() = default;

		/// Client area, physical pixels.
		[[nodiscard]] virtual std::uint32_t width() const = 0;
		/// @overload
		[[nodiscard]] virtual std::uint32_t height() const = 0;
		/// 1.0 at 96 dpi (100 %).
		[[nodiscard]] virtual float dpiScale() const = 0;
		/// True while the window is minimised.
		[[nodiscard]] virtual bool isMinimized() const = 0;
		/// True when the window has the keyboard focus.
		[[nodiscard]] virtual bool hasFocus() const = 0;

		/// Changes the text of the title bar.
		virtual void setTitle(std::string_view title) = 0;
		/// Changes the shape of the mouse over the client area, until the next call. Costs nothing if it is already this one.
		virtual void setCursor(Cursor cursor) = 0;

		/// The OS handles, for the RHI.
		[[nodiscard]] virtual NativeWindowHandle nativeHandle() const = 0;

	protected:
		Window() = default;
	};

}