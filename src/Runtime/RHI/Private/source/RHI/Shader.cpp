#include "RHI/Shader.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include "Logging/Logger.h"
#include "Platform/Platform.h"

namespace lattice::rhi {
	namespace {
		/// The stage's part of a shader file name (ADR-0017, section 4).
		std::string_view stageSuffix(ShaderStage stage)
		{
			switch (stage) {
			case ShaderStage::Vertex:  return "vs";
			case ShaderStage::Pixel:   return "ps";
			case ShaderStage::Compute: return "cs";
			}
			return "unknown";
		}

		/// The name of a backend, for the log.
		std::string_view backendName(Backend backend)
		{
			switch (backend) {
			case Backend::Auto:   return "Auto";
			case Backend::D3D12:  return "D3D12";
			case Backend::Vulkan: return "Vulkan";
			case Backend::OpenGL: return "OpenGL";
			}
			return "unknown";
		}

		/// The extension of the compiled files a backend reads; empty when the build makes none
		/// for it yet (.spv comes with the Vulkan backend, ADR-0017, section 3).
		std::string_view extension(Backend backend)
		{
			switch (backend) {
			case Backend::D3D12:  return ".dxil";
			case Backend::Auto:
			case Backend::Vulkan:
			case Backend::OpenGL: return {};
			}
			return {};
		}
	}

	std::optional<ShaderBytecode> loadShader(Backend backend, std::string_view name, ShaderStage stage)
	{
		const std::string_view ext = extension(backend);
		if (ext.empty()) {
			LATTICE_LOG_ERROR(Renderer, "No compiled shaders for backend {}: cannot load {}.{}",
				backendName(backend), name, stageSuffix(stage));
			return std::nullopt;
		}

		// shaders/Triangle.vs.dxil next to the executable.
		std::string fileName{name};
		fileName += '.';
		fileName += stageSuffix(stage);
		fileName += ext;
		const std::filesystem::path path = platform::executableDirectory() / "shaders" / fileName;

		// Binary: no newline translation. ate: start at the end, so that tellg() is the size.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file) {
			LATTICE_LOG_ERROR(Renderer, "Could not open shader {}", path.string());
			return std::nullopt;
		}

		const std::streamsize size = file.tellg();
		if (size <= 0) {
			LATTICE_LOG_ERROR(Renderer, "Shader {} is empty", path.string());
			return std::nullopt;
		}

		std::vector<std::byte> code(static_cast<std::size_t>(size));
		file.seekg(0);
		if (!file.read(reinterpret_cast<char*>(code.data()), size)) {
			LATTICE_LOG_ERROR(Renderer, "Could not read shader {}", path.string());
			return std::nullopt;
		}

		return ShaderBytecode{stage, std::move(code)};
	}
}
