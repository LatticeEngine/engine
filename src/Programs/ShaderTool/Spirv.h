#pragma once

/// @file
/// Finds the resources of a shader compiled for Vulkan (ADR-0027, section 6), without a library: SPIR-V
/// says where each one is bound in a few simple instructions.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "RHI/Shader.h"

namespace lattice::shadertool {
	/// One resource a SPIR-V module declares.
	struct SpirvResource {
		std::uint32_t set{ 0 };		///< its descriptor set: a group of resources. The engine uses only set 0
		std::uint32_t binding{ 0 };	///< its number in the set: rhi::spirvBinding gives it from the register
		std::string name;			///< as written in the HLSL, for the messages; empty if the module has no names
	};

	/// The resources of a SPIR-V module, sorted by set, then by binding. Those the shader declares without reading
	/// them are included, if DXC left them.
	/// Returns nothing if code is not SPIR-V, or if it is cut. It logs nothing: the caller knows the file.
	[[nodiscard]] std::optional<std::vector<SpirvResource>> readSpirvResources(std::span<const std::byte> code);

	/// Whether the two compilations of a shader read the same resources at the same places. The bindings come from
	/// the DXIL and go into both .shader files: if the SPIR-V disagreed, Vulkan would give the shader the wrong
	/// resource without a word.
	/// Returns the message of the first problem: a resource that is not where rhi::spirvBinding says, one that
	/// only the SPIR-V has, or one outside set 0. Returns nothing if all is well.
	[[nodiscard]] std::optional<std::string> findBindingError(std::span<const rhi::ShaderBinding> bindings, std::span<const SpirvResource> resources);
}
