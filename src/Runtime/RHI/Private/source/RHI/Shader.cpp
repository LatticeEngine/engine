#include "RHI/Shader.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include "Logging/Logger.h"
#include "Platform/Platform.h"
#include "RHI/ShaderFile.h"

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

		/// The end of the .shader file names a backend reads, and the bytecode format inside;
		/// nothing when the build makes no shaders for it yet (ADR-0018, section 5).
		struct BackendFiles {
			std::string_view suffix;
			ShaderFormat format;
		};

		std::optional<BackendFiles> backendFiles(Backend backend)
		{
			switch (backend) {
			case Backend::D3D12:  return BackendFiles{".d3d12.shader", ShaderFormat::DXIL};
			case Backend::Vulkan: return BackendFiles{".vulkan.shader", ShaderFormat::SPIRV};
			case Backend::Auto:
			case Backend::OpenGL: return std::nullopt;
			}
			return std::nullopt;
		}
	}

	std::optional<ShaderBytecode> loadShader(Backend backend, std::string_view name, ShaderStage stage)
	{
		const std::optional<BackendFiles> files = backendFiles(backend);
		if (!files) {
			LATTICE_LOG_ERROR(Renderer, "No compiled shaders for backend {}: cannot load {}.{}",
				backendName(backend), name, stageSuffix(stage));
			return std::nullopt;
		}

		// shaders/Triangle.vs.d3d12.shader next to the executable.
		std::string fileName{name};
		fileName += '.';
		fileName += stageSuffix(stage);
		fileName += files->suffix;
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

		std::vector<std::byte> bytes(static_cast<std::size_t>(size));
		file.seekg(0);
		if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
			LATTICE_LOG_ERROR(Renderer, "Could not read shader {}", path.string());
			return std::nullopt;
		}

		// decodeShaderFile logs its own errors, with the path.
		std::optional<ShaderBytecode> shader = decodeShaderFile(bytes, files->format, path.string());
		if (!shader) {
			return std::nullopt;
		}
		if (shader->stage != stage) {
			LATTICE_LOG_ERROR(Renderer, "Shader {} holds a {} shader, not a {} shader",
				path.string(), stageSuffix(shader->stage), stageSuffix(stage));
			return std::nullopt;
		}
		return shader;
	}
}
