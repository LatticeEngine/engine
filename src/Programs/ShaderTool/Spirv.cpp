#include "ShaderTool/Spirv.h"

#include <algorithm>
#include <cstring>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "RHI/ShaderFile.h"

namespace lattice::shadertool {
	namespace {
		// The numbers of the SPIR-V specification.
		constexpr std::uint32_t kMagic = 0x07230203;	// the first word of every module
		constexpr std::size_t kHeaderWords = 5;
		constexpr std::uint32_t kOpName = 5;			// id, then the name
		constexpr std::uint32_t kOpDecorate = 71;		// id, which decoration, then its value
		constexpr std::uint32_t kDecorationBinding = 33;
		constexpr std::uint32_t kDecorationDescriptorSet = 34;

		/// What the instructions seen so far say about one id.
		struct Found {
			std::string name;
			std::uint32_t set{ 0 };
			std::optional<std::uint32_t> binding;	///< only resources have one
		};

		/// A text in SPIR-V: four characters per word, the first in the lowest bits, up to a zero.
		std::string readName(std::span<const std::uint32_t> words)
		{
			std::string name;
			for (const std::uint32_t word : words) {
				for (std::uint32_t shift = 0; shift < 32; shift += 8) {
					const char c = static_cast<char>((word >> shift) & 0xFF);
					if (c == '\0') {
						return name;
					}
					name += c;
				}
			}
			return name;
		}
	}

	std::optional<std::vector<SpirvResource>> readSpirvResources(std::span<const std::byte> code)
	{
		if (code.size() % sizeof(std::uint32_t) != 0 || code.size() < kHeaderWords * sizeof(std::uint32_t)) {
			return std::nullopt;
		}
		// A copy: nothing says that the bytes are aligned as words must be.
		std::vector<std::uint32_t> words(code.size() / sizeof(std::uint32_t));
		std::memcpy(words.data(), code.data(), code.size());
		if (words[0] != kMagic) {
			return std::nullopt;
		}

		// The name, the set and the binding of a resource are in three instructions, which share its id.
		std::unordered_map<std::uint32_t, Found> found;
		std::size_t i = kHeaderWords;
		while (i < words.size()) {
			// The first word of an instruction: its size in words, this one included, then its code.
			const std::uint32_t size = words[i] >> 16;
			const std::uint32_t opcode = words[i] & 0xFFFF;
			// With 0, the loop would never end.
			if (size == 0 || size > words.size() - i) {
				return std::nullopt;
			}

			if (opcode == kOpName && size >= 3) {
				found[words[i + 1]].name = readName(std::span<const std::uint32_t>(words).subspan(i + 2, size - 2));
			}
			else if (opcode == kOpDecorate && size >= 4) {
				const std::uint32_t id = words[i + 1];
				const std::uint32_t decoration = words[i + 2];
				const std::uint32_t value = words[i + 3];
				if (decoration == kDecorationBinding) {
					found[id].binding = value;
				}
				else if (decoration == kDecorationDescriptorSet) {
					found[id].set = value;
				}
			}
			i += size;
		}

		// Almost everything has a name, even main: only what has a binding is a resource.
		std::vector<SpirvResource> resources;
		for (auto& entry : found) {
			Found& info = entry.second;
			if (info.binding) {
				resources.push_back(SpirvResource{ info.set, *info.binding, std::move(info.name) });
			}
		}
		// The map has no order: without this, the messages would change from one build to the next.
		std::sort(resources.begin(), resources.end(), [](const SpirvResource& a, const SpirvResource& b) {
			return std::tie(a.set, a.binding, a.name) < std::tie(b.set, b.binding, b.name);
		});
		return resources;
	}

	std::optional<std::string> findBindingError(std::span<const rhi::ShaderBinding> bindings, std::span<const SpirvResource> resources)
	{
		// What the DXIL reads must be in the SPIR-V.
		for (const rhi::ShaderBinding& binding : bindings) 
		{
			const std::uint32_t number = rhi::spirvBinding(binding.kind, binding.slot);
			if (!std::any_of(resources.begin(), resources.end(), [&](const SpirvResource& resource) { return resource.binding == number; }))
				return binding.name + " (" + rhi::registerLetter(binding.kind) + std::to_string(binding.slot) + ") should be at binding " + std::to_string(number) + " in the SPIR-V, and is not there";
		}

		// The SPIR-V must have nothing more: the pipeline is made from the bindings of the DXIL.
		for (const SpirvResource& resource : resources) {
			if (resource.set != 0) {
				return resource.name + " is in descriptor set " + std::to_string(resource.set) + " in the SPIR-V: only set 0 is used";
			}
			const bool isRead = std::any_of(bindings.begin(), bindings.end(), [&](const rhi::ShaderBinding& binding) {
				return rhi::spirvBinding(binding.kind, binding.slot) == resource.binding;
			});
			if (!isRead) {
				return resource.name + " is at binding " + std::to_string(resource.binding) + " in the SPIR-V, but the DXIL does not read it";
			}
		}

		return std::nullopt;
	}
}
