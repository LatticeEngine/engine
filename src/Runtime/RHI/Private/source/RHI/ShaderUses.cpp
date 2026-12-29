#include "RHI/ShaderUses.h"

#include <bit>
#include <string>

#include "Logging/Logger.h"

namespace lattice::rhi {
	namespace {
		const char* stageName(ShaderStage stage)
		{
			switch (stage)
			{
			case ShaderStage::Vertex:	return "vertex";
			case ShaderStage::Pixel:	return "pixel";
			case ShaderStage::Compute:	return "compute";
			}
			return "unknown";
		}
	}

	std::optional<ShaderUses> usesOf(std::span<const ShaderBytecode* const> shaders, std::string_view name)
	{
		ShaderUses uses;
		// Which register a shader uses, by its letter: "t3".
		const auto registerName = [](const ShaderBinding& binding) {
			return registerLetter(binding.kind) + std::to_string(binding.slot);
		};
		// Notes the size a shader expects at a slot. False if a shader before it expects another one.
		const auto setSize = [&](std::uint32_t& size, const ShaderBinding& binding) {
			if (size != 0 && size != binding.size)
			{
				LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot {} is read as {} bytes by one shader and {} bytes by the other", name, registerName(binding), size, binding.size);
				return false;
			}
			size = binding.size;
			return true;
		};

		bool isCompute = false;
		std::uint32_t flatRead = 0;			// bit N for tN, read as a Texture2D
		for (const ShaderBytecode* shader : shaders)
		{
			isCompute = shader->stage == ShaderStage::Compute;
			for (const ShaderBinding& binding : shader->bindings)
			{
				if (binding.slot >= maxSlots(binding.kind))
				{
					LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": its {} shader reads slot {}, the last slot is {}{}", name, stageName(shader->stage), registerName(binding), registerLetter(binding.kind), maxSlots(binding.kind) - 1);
					return std::nullopt;
				}

				const std::uint32_t bit = 1u << binding.slot;
				switch (binding.kind)
				{
				case ShaderBindingKind::ConstantBuffer:
					if (!setSize(uses.constantSizes[binding.slot], binding))
						return std::nullopt;
					uses.constantsRead |= bit;
					break;
				case ShaderBindingKind::Texture:
					uses.texturesRead |= bit;
					flatRead |= bit;
					break;
				case ShaderBindingKind::TextureCube:
					uses.texturesRead |= bit;
					uses.cubesRead |= bit;
					break;
				case ShaderBindingKind::Buffer:
					if (!setSize(uses.bufferStrides[binding.slot], binding))
						return std::nullopt;
					uses.buffersRead |= bit;
					break;
				case ShaderBindingKind::Sampler:
					uses.samplersRead |= bit;
					break;
				case ShaderBindingKind::StorageBuffer:
					uses.storageStrides[binding.slot] = binding.size;
					uses.storageBuffersUsed |= bit;
					break;
				case ShaderBindingKind::StorageTexture:
					uses.storageTexturesUsed |= bit;
					break;
				case ShaderBindingKind::StorageTextureArray:
					uses.storageTexturesUsed |= bit;
					uses.cubesWritten |= bit;
					break;
				}
			}
		}

		const std::uint32_t storageUsed = uses.storageBuffersUsed | uses.storageTexturesUsed;
		if (storageUsed != 0 && !isCompute)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": it uses u{}, only a compute shader can write to a resource", name, std::countr_zero(storageUsed));
			return std::nullopt;
		}
		// loadShader checks it inside a shader, not between two.
		if (const std::uint32_t both = uses.texturesRead & uses.buffersRead; both != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot t{} is a texture for one shader and a buffer for the other", name, std::countr_zero(both));
			return std::nullopt;
		}

		if (const std::uint32_t both = flatRead & uses.cubesRead; both != 0)
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create pipeline \"{}\": slot t{} is a cube for one shader and a flat texture for the other", name, std::countr_zero(both));
			return std::nullopt;
		}
		return uses;
	}
}
