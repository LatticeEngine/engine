#include "Platform/FileDialog.h"

#include "Logging/Logger.h"
#include "Platform/Window.h"
#include "Platform/Windows/Win32EventQueue.h"
#include "Platform/Windows/Win32Text.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>	// IFileDialog; after windows.h
#include <wrl/client.h>

namespace lattice::platform {
	namespace {
		using Microsoft::WRL::ComPtr;

		// COM, as long as it exists. A thread that already has it in the other mode can use it too.
		class Com {
		public:
			Com() : _result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
			~Com()
			{
				if (SUCCEEDED(_result))
					CoUninitialize();
			}
			Com(const Com&) = delete;
			Com& operator=(const Com&) = delete;

		private:
			HRESULT _result;
		};

		std::optional<std::filesystem::path> ask(const CLSID& kind, Window& owner, const std::string& title, const FileType& type,
			const std::filesystem::path& folder, const std::filesystem::path& name)
		{
			const Com com;
			ComPtr<IFileDialog> dialog;
			if (FAILED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
			{
				LATTICE_LOG_ERROR(Core, "Windows could not open the window that asks for a file");
				return {};
			}

			FILEOPENDIALOGOPTIONS options = 0;
			dialog->GetOptions(&options);
			dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);	// a real file; and the current directory stays
			dialog->SetTitle(win32::toWide(title).c_str());
			const std::wstring extension = type.extensions.empty() ? std::wstring() : win32::toWide(type.extensions.front());
			const std::wstring typeName = win32::toWide(type.name);
			std::wstring pattern;
			for (const std::string& each : type.extensions)
				pattern += (pattern.empty() ? L"*." : L";*.") + win32::toWide(each);
			const COMDLG_FILTERSPEC filter{ typeName.c_str(), pattern.c_str() };
			dialog->SetFileTypes(1, &filter);
			dialog->SetDefaultExtension(extension.c_str());
			if (!name.empty())
				dialog->SetFileName(name.c_str());

			// Windows wants its own separators here.
			std::filesystem::path start = folder;
			start.make_preferred();
			ComPtr<IShellItem> item;
			if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&item))))
				dialog->SetFolder(item.Get());

			// It has its own loop, which gives our window its messages too: the keys that go up, the focus.
			win32::eventQueue().clear();
			const HRESULT shown = dialog->Show(static_cast<HWND>(owner.nativeHandle().hwnd));
			win32::keepEvents();
			if (FAILED(shown))
				return {};	// cancelled

			ComPtr<IShellItem> chosen;
			PWSTR path = nullptr;
			if (FAILED(dialog->GetResult(&chosen)) || FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path)))
				return {};
			std::filesystem::path result(path);
			CoTaskMemFree(path);
			return result;
		}
	}

	std::optional<std::filesystem::path> askOpenFile(Window& owner, const std::string& title, const FileType& type, const std::filesystem::path& folder)
	{
		return ask(CLSID_FileOpenDialog, owner, title, type, folder, {});
	}

	std::optional<std::filesystem::path> askSaveFile(Window& owner, const std::string& title, const FileType& type, const std::filesystem::path& suggested)
	{
		return ask(CLSID_FileSaveDialog, owner, title, type, suggested.parent_path(), suggested.filename());
	}
}
