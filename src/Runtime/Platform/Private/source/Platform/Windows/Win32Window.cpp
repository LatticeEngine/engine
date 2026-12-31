#include "Platform/Window.h"
#include "Platform/Windows/Win32EventQueue.h"
#include "Platform/Windows/Win32Input.h"
#include "Platform/Windows/Win32Text.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>

namespace lattice::platform::win32 {
    namespace {
		constexpr const wchar_t* CLASS_NAME = L"LatticeWindow";
		LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

		// The shapes are those of Windows: shared, never destroyed.
		HCURSOR loadCursor(Cursor cursor)
		{
			switch (cursor) {
			case Cursor::Arrow: return LoadCursorW(nullptr, IDC_ARROW);
			case Cursor::Text: return LoadCursorW(nullptr, IDC_IBEAM);
			case Cursor::ResizeHorizontal: return LoadCursorW(nullptr, IDC_SIZEWE);
			case Cursor::ResizeVertical: return LoadCursorW(nullptr, IDC_SIZENS);
			}
			return LoadCursorW(nullptr, IDC_ARROW);
		}

		void registerClassOnce()
		{
			static const bool registered = [] {
				// We handle the DPI ourselves: without this, Windows stretches the window
				// (blurry) and reports wrong sizes on a screen scaled above 100 %.
				SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

				WNDCLASSEXW wc{};
				wc.cbSize = sizeof(WNDCLASSEXW);
				wc.style = CS_HREDRAW | CS_VREDRAW;
				wc.lpfnWndProc = windowProc;
				wc.hInstance = GetModuleHandleW(nullptr);
				wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
				wc.lpszClassName = CLASS_NAME;
				return RegisterClassExW(&wc) != 0;
				}();
			(void)registered;
		}

		class Win32Window final : public Window
		{
		public:
			explicit Win32Window(const WindowDesc& desc);
			~Win32Window() override;

			[[nodiscard]] bool isValid() const noexcept;

			[[nodiscard]] std::uint32_t width() const override;
			[[nodiscard]] std::uint32_t height() const override;
			[[nodiscard]] float dpiScale() const override;
			[[nodiscard]] bool isMinimized() const override;
			[[nodiscard]] bool hasFocus() const override;
			void setTitle(std::string_view title) override;
			void setCursor(Cursor cursor) override;
			[[nodiscard]] NativeWindowHandle nativeHandle() const override;

			LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
			void onMouseButton(MouseButton button, bool down, WPARAM wParam);

			friend LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

		private:
			HWND hwnd_ = nullptr;
			std::uint32_t width_ = 0;
			std::uint32_t height_ = 0;
			float dpiScale_ = 1.0f;
			bool minimized_ = false;
			bool focused_ = false;
			Cursor cursor_ = Cursor::Arrow;
			Utf16Decoder decoder_;
		};

		// Every message of every Lattice window arrives here: find the Win32Window it belongs to and hand the message to it.
		LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
		{
			// The very first message: CreateWindowExW passed our object (its last argument).
			// Store it in the window's user data, where the next messages will find it.
			if (msg == WM_NCCREATE) {
				const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
				auto* window = static_cast<Win32Window*>(create->lpCreateParams);
				window->hwnd_ = hwnd;	// friend: allowed to set it, before CreateWindowExW returns
				SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
			}

			auto* window = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			if (window == nullptr)
				return DefWindowProcW(hwnd, msg, wParam, lParam);	// a few messages come before WM_NCCREATE

			return window->handleMessage(msg, wParam, lParam);
		}

		Win32Window::Win32Window(const WindowDesc& desc)
		{
			registerClassOnce();

			// A normal window: title bar, borders, minimize, maximize, close. Without the thick
			// frame and the maximize button, the user cannot resize it.
			DWORD style = WS_OVERLAPPEDWINDOW;
			if (!desc.resizable)
				style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);

			// The size asked for is the client area (where we draw): add the title bar and the
			// borders around it, at the screen's scale, to get the size of the whole window.
			RECT rect{ 0, 0, static_cast<LONG>(desc.width), static_cast<LONG>(desc.height) };
			AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());

			const std::wstring title = toWide(desc.title);
			hwnd_ = CreateWindowExW(
				0,								// no extended style
				CLASS_NAME, title.c_str(), style,
				CW_USEDEFAULT, CW_USEDEFAULT,	// position: let Windows choose
				rect.right - rect.left, rect.bottom - rect.top,
				nullptr, nullptr,				// no parent window, no menu
				GetModuleHandleW(nullptr),
				this);							// found again by windowProc in WM_NCCREATE
			if (hwnd_ == nullptr)
				return;							// isValid() says false, create() returns nullptr

			if (desc.visible)
				ShowWindow(hwnd_, SW_SHOW);

			// Read the real state back from Windows rather than trusting what we asked for.
			RECT client{};
			GetClientRect(hwnd_, &client);
			width_ = static_cast<std::uint32_t>(client.right);
			height_ = static_cast<std::uint32_t>(client.bottom);
			dpiScale_ = win32::dpiScale(GetDpiForWindow(hwnd_));
			focused_ = (GetFocus() == hwnd_);
		}

		Win32Window::~Win32Window()
		{
			if (hwnd_ == nullptr)
				return;

			// Windows still sends messages while the window is destroyed (WM_KILLFOCUS, WM_DESTROY...).
			// Unhook the object first: they go to DefWindowProcW, not to an object being destroyed.
			SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
			DestroyWindow(hwnd_);
		}

		bool Win32Window::isValid() const noexcept { return hwnd_ != nullptr; }

		std::uint32_t Win32Window::width() const { return width_; }
		std::uint32_t Win32Window::height() const { return height_; }
		float Win32Window::dpiScale() const { return dpiScale_; }
		bool Win32Window::isMinimized() const { return minimized_; }
		bool Win32Window::hasFocus() const { return focused_; }

		void Win32Window::setTitle(std::string_view title)
		{
			SetWindowTextW(hwnd_, toWide(title).c_str());
		}

		void Win32Window::setCursor(Cursor cursor)
		{
			if (cursor == cursor_)
				return;
			cursor_ = cursor;

			// Windows only asks for the shape when the mouse moves (WM_SETCURSOR), and never while a button is held: change it now, if
			// the mouse is ours.
			POINT mouse{};
			if (GetCapture() == hwnd_ || (GetCursorPos(&mouse) && WindowFromPoint(mouse) == hwnd_))
				SetCursor(loadCursor(cursor_));
		}

		NativeWindowHandle Win32Window::nativeHandle() const
		{
			return { hwnd_, GetModuleHandleW(nullptr) };
		}

		LRESULT Win32Window::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
		{
			switch (msg) {
			case WM_CLOSE:
				// The close button, Alt+F4: tell the application, which decides. Returning 0 here
				// stops DefWindowProcW from destroying the window.
				eventQueue().push_back(WindowClosed{});
				return 0;

			case WM_SIZE: {
				// The new size of the client area, packed in lParam: width low, height high.
				const auto width = static_cast<std::uint32_t>(LOWORD(lParam));
				const auto height = static_cast<std::uint32_t>(HIWORD(lParam));

				if (wParam == SIZE_MINIMIZED) {
					// Minimized: the size is 0 x 0. Keep the last real one (a swap chain of zero
					// pixels cannot be created), just say it is minimized.
					if (!minimized_) {
						minimized_ = true;
						eventQueue().push_back(WindowMinimized{});
					}
					return 0;
				}

				if (minimized_) {
					minimized_ = false;
					eventQueue().push_back(WindowRestored{});
				}
				if (width != width_ || height != height_) {
					width_ = width;
					height_ = height;
					eventQueue().push_back(WindowResized{ width, height });
				}
				return 0;
			}
			case WM_SETFOCUS:
			case WM_KILLFOCUS:
				focused_ = (msg == WM_SETFOCUS);
				if (!focused_)
					decoder_.reset();	// half an emoji typed before losing the focus: dropped
				eventQueue().push_back(WindowFocusChanged{ focused_ });
				return 0;

			case WM_KEYDOWN:
			case WM_SYSKEYDOWN:
			case WM_KEYUP:
			case WM_SYSKEYUP: {
				// lParam: scan code in bits 16-23, extended flag in bit 24, "was already down"
				// in bit 30 (the auto-repeats of a held key).
				const auto scanCode = static_cast<std::uint16_t>((lParam >> 16) & 0xFF);
				const bool extended = ((lParam >> 24) & 1) != 0;
				const Key key = keyFromScanCode(scanCode, extended);

				if (key != Key::Unknown) {
					if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
						const bool repeat = ((lParam >> 30) & 1) != 0;
						eventQueue().push_back(KeyPressed{ key, repeat });
					}
					else {
						eventQueue().push_back(KeyReleased{ key });
					}
				}
				break;	// on to DefWindowProcW: Alt+F4 and Alt+Space must keep working
			}
			case WM_CHAR:
				// One UTF-16 unit, made by TranslateMessage from the keys and the layout. An emoji
				// comes as two: the decoder keeps the first and gives the code point with the second.
				if (const auto codepoint = decoder_.feed(static_cast<char16_t>(wParam)))
					eventQueue().push_back(TextInput{ *codepoint });
				return 0;
			case WM_SETCURSOR:
				// The mouse moved: which shape? Ours in the client area, the one of Windows on the borders.
				if (LOWORD(lParam) != HTCLIENT)
					break;
				SetCursor(loadCursor(cursor_));
				return TRUE;
			case WM_MOUSEMOVE:
				// Client coordinates, packed like WM_SIZE but signed: outside the window (while a
				// button is held) they can be negative, which LOWORD would turn into 65535.
				eventQueue().push_back(MouseMoved{ static_cast<float>(GET_X_LPARAM(lParam)),
												   static_cast<float>(GET_Y_LPARAM(lParam)) });
				return 0;

			case WM_LBUTTONDOWN: onMouseButton(MouseButton::Left, true, wParam);    return 0;
			case WM_LBUTTONUP:   onMouseButton(MouseButton::Left, false, wParam);   return 0;
			case WM_RBUTTONDOWN: onMouseButton(MouseButton::Right, true, wParam);   return 0;
			case WM_RBUTTONUP:   onMouseButton(MouseButton::Right, false, wParam);  return 0;
			case WM_MBUTTONDOWN: onMouseButton(MouseButton::Middle, true, wParam);  return 0;
			case WM_MBUTTONUP:   onMouseButton(MouseButton::Middle, false, wParam); return 0;

			case WM_XBUTTONDOWN:
			case WM_XBUTTONUP: {
				// The two side buttons share one message; which one is in wParam.
				const MouseButton button = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? MouseButton::X1 : MouseButton::X2;
				onMouseButton(button, msg == WM_XBUTTONDOWN, wParam);
				return TRUE;	// Windows' rule for these two messages
			}

			case WM_MOUSEWHEEL:
				// 120 per notch (finer on some mice), positive away from the user.
				eventQueue().push_back(MouseWheel{ wheelNotches(GET_WHEEL_DELTA_WPARAM(wParam)) });
				return 0;
			case WM_DPICHANGED: {
				// The window moved to a screen with another scale (or the user changed it).
				// The new dpi is in wParam (the same value twice: x and y).
				dpiScale_ = win32::dpiScale(LOWORD(wParam));
				eventQueue().push_back(DpiChanged{ dpiScale_ });

				// lParam: the size and place Windows suggests at the new scale. Take it, so that the
				// window keeps the same look. SetWindowPos sends WM_SIZE: WindowResized follows.
				const auto* suggested = reinterpret_cast<const RECT*>(lParam);
				SetWindowPos(hwnd_, nullptr,
					suggested->left, suggested->top,
					suggested->right - suggested->left, suggested->bottom - suggested->top,
					SWP_NOZORDER | SWP_NOACTIVATE);
				return 0;
			}
			}

			// Every message we do not handle: Windows' default behaviour.
			return DefWindowProcW(hwnd_, msg, wParam, lParam);
		}
    }

	void Win32Window::onMouseButton(MouseButton button, bool down, WPARAM wParam)
	{
		if (down) {
			// Keep receiving the mouse while a button is held, even outside the window: the
			// release must arrive, or the button would stay "held" for Input.
			SetCapture(hwnd_);
			eventQueue().push_back(MouseButtonPressed{ button });
			return;
		}

		eventQueue().push_back(MouseButtonReleased{ button });

		// wParam: the buttons still held. Release the capture when none is left.
		constexpr WPARAM anyButton = MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2;
		if ((wParam & anyButton) == 0)
			ReleaseCapture();
	}
}

namespace lattice::platform {

	std::unique_ptr<Window> Window::create(const WindowDesc& desc)
	{
		auto window = std::make_unique<win32::Win32Window>(desc);
		if (!window->isValid())
			return nullptr;		// CreateWindowExW failed
		return window;			// unique_ptr<Win32Window> becomes unique_ptr<Window>
	}

}